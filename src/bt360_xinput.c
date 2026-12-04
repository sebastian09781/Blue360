#include "bt360_xinput.h"
#include "bt360_host.h"
#include "bt360_remap.h"
#include "bt360_detour.h"
#include "bt360_log.h"
#include "krnl_usbd.h"
#include <string.h>

/*
 * Verified Xbox 360 virtual XInput injection:
 * - xboxkrnl ord 486: XInputdReadState(dwDeviceContext, pdwPacketNumber, pInputData, pfUnk)
 * - xam.xex  ord 401: XamInputGetState(dwUserIndex, dwFlags, pState)
 * - xam.xex  ord 402: XamInputSetState(dwUserIndex, dwFlags, pVibration, amp, freq, off)
 * - xam.xex  ord 685: XamInputGetCapabilitiesEx(unk, dwUserIndex, dwFlags, pCapsEx)
 * - xam.xex  ord 656: XNotifyQueueUI(type, userIndex, priority, wszText, context)
 * - xam.xex  ord 1286: XamInputSendXenonButtonPress(dwUserIndex)
 * - XamUserBindDeviceCallback: retail 17559 0x816D9060 / devkit 17489 0x817A34B8 (verified by signature!)
 */

#define BT_VIRTUAL_CTX_BASE    0x10000005u
#define BT_VIRTUAL_UID_BASE    0xA7553952u

#define XNOTIFY_TYPE_PREFERRED_REVIEW 14u /* Standard XNotify toast — requires ZERO XAM patch! */

typedef struct _XINPUT_CAPABILITIES_EX_K {
    BYTE             Type;
    BYTE             SubType;
    WORD             Flags;
    XINPUT_GAMEPAD   Gamepad;
    XINPUT_VIBRATION Vibration;
    DWORD            unk1;
    DWORD            unk2;
    DWORD            unk3;
} XINPUT_CAPABILITIES_EX_K;

typedef NTSTATUS (*FN_XINPUTD_READ_STATE)(DWORD dwDeviceContext, PDWORD pdwPacketNumber, PXINPUT_GAMEPAD pInputData, PBOOL pfUnk);
typedef DWORD    (*FN_XAM_INPUT_GET_STATE)(DWORD dwUserIndex, DWORD dwFlags, XINPUT_STATE* pState);
typedef DWORD    (*FN_XAM_INPUT_SET_STATE)(DWORD dwUserIndex, DWORD dwFlags, XINPUT_VIBRATION* pVib, BYTE bAmp, BYTE bFreq, BYTE bOff);
typedef DWORD    (*FN_XAM_INPUT_GET_CAPS_EX)(DWORD unk, DWORD dwUserIndex, DWORD dwFlags, XINPUT_CAPABILITIES_EX_K* pCaps);
typedef VOID     (*FN_XNOTIFY_QUEUE_UI)(DWORD type, DWORD userIndex, DWORD priority, LPCWSTR text, ULONGLONG context);
typedef DWORD    (*FN_XAM_SEND_XENON_BTN)(DWORD dwUserIndex);
typedef int      (*FN_XAM_USER_BIND_DEVICE)(DWORD controllerId, DWORD deviceContext, BYTE category, BYTE disconnect, BYTE* outUserIndex);
typedef BOOL     (*FN_XAM_IS_UI_ACTIVE)(VOID);

typedef struct _BT_VIRTUAL_PAD {
    volatile BOOL  active;    /* TRUE while a BT/USB pad is currently feeding this slot */
    volatile BOOL  xamBound;  /* TRUE once bound in XAM; kept bound & reused across disconnects to avoid XAM unbind crash! */
    uint8_t        userIndex;
    uint8_t        isUsb;
    uint8_t        padType;
    uint8_t        batteryInfo; /* BT360_BATT_UNKNOWN or (pct 0..100 | BT360_BATT_CHARGING_BIT) */
    uint8_t        deviceId[6];
    char           name[BT360_IPC_NAME_LEN];
    DWORD          deviceContext;
    DWORD          packetNumber;
    XINPUT_GAMEPAD rawState;
    BOOL           rawGuide;
    XINPUT_GAMEPAD state;
    BOOL           guidePressed;
    DWORD          lastGuideTick; /* when the current Guide press started */
    BOOL           guideHeld;     /* Guide already fired for this press (one Guide per press) */
    BOOL           guideOffSent;  /* long-hold power-off already requested for this press */
    uint8_t        rumbleLeft;
    uint8_t        rumbleRight;
    volatile BOOL  rumbleDirty;
    BOOL           testRumbleActive;
    DWORD          testRumbleEndTick;
} BT_VIRTUAL_PAD;

static BT_VIRTUAL_PAD g_pads[BT360_MAX_VIRTUAL_PADS];
static ULONG          g_padLock = 0;
static DWORD          g_pendingGuideMask;
static BOOL           g_guideDispatchBusy;

static BT_DETOUR g_detourReadState;
static BT_DETOUR g_detourGetCaps;
static BT_DETOUR g_detourSetState;

static FN_XAM_INPUT_GET_STATE  g_fnXamInputGetState = NULL;
static FN_XNOTIFY_QUEUE_UI     g_fnXNotifyQueueUI   = NULL;
static FN_XAM_SEND_XENON_BTN   g_fnSendXenonBtn     = NULL;
static FN_XAM_USER_BIND_DEVICE g_fnUserBindDevice   = NULL;
static FN_XAM_IS_UI_ACTIVE     g_fnXamIsUIActive    = NULL;
static BOOL                    g_xinputReady        = FALSE;

/* Guide-only volume & quick-scan state (updated from Hook_XInputdReadState ONLY when g_uiActive == TRUE!) */
static volatile BOOL           g_uiActive           = FALSE;
static volatile DWORD          g_uiPollTick;
static VOID ui_settings_thread(PVOID context);
static volatile DWORD          g_guideOwnerCtx      = 0;
static volatile LONG           g_guideRightY        = 0;
static volatile LONG           g_guideButtons       = 0;
static volatile DWORD          g_guideInputTick     = 0;
static DWORD                   g_comboStartTick     = 0;
static BOOL                    g_comboTriggered     = FALSE;
static DWORD                   g_volHotkeyLastTick  = 0;
static BOOL                    g_muteBtnHeld        = FALSE;

static int find_slot_by_user(DWORD userIndex) {
    int i;
    for (i = 0; i < (int)BT360_MAX_VIRTUAL_PADS; i++) {
        if ((g_pads[i].active || g_pads[i].xamBound) && g_pads[i].userIndex == (uint8_t)userIndex) {
            return i;
        }
    }
    return -1;
}

/* Verify XamUserBindDeviceCallback signature: 7C 8B 23 78 | 7C A4 2B 78 | 54 CA 06 3F */
static BOOL check_bind_sig(DWORD addr) {
    const uint32_t* p = (const uint32_t*)(uintptr_t)addr;
    return (p[0] == 0x7C8B2378u && p[1] == 0x7CA42B78u && p[2] == 0x54CA063Fu) ? TRUE : FALSE;
}

static FN_XAM_USER_BIND_DEVICE locate_xam_bind_callback(VOID) {
    DWORD addr;

    /* Fast path: exact verified 17559 retail & 17489 devkit addresses */
    if (check_bind_sig(0x816D9060u)) {
        BtLog_Printf("XAM: XamUserBindDeviceCallback verificado en 0x816D9060 (retail 17559)");
        return (FN_XAM_USER_BIND_DEVICE)(uintptr_t)0x816D9060u;
    }
    if (check_bind_sig(0x817A34B8u)) {
        BtLog_Printf("XAM: XamUserBindDeviceCallback verificado en 0x817A34B8 (devkit 17489)");
        return (FN_XAM_USER_BIND_DEVICE)(uintptr_t)0x817A34B8u;
    }

    /* Fallback scan inside xam.xex .text range */
    for (addr = 0x81680000u; addr < 0x817F0000u; addr += 4u) {
        if (check_bind_sig(addr)) {
            BtLog_Printf("XAM: XamUserBindDeviceCallback encontrado por firma en 0x%08lX", (unsigned long)addr);
            return (FN_XAM_USER_BIND_DEVICE)(uintptr_t)addr;
        }
    }

    BtLog_Printf("XAM WARN: No se encontro firma de XamUserBindDeviceCallback!");
    return NULL;
}

static __inline VOID capture_and_strip_guide_audio(DWORD ctx, PXINPUT_GAMEPAD pPad) {
    if (g_uiActive && (DWORD)(GetTickCount() - g_uiPollTick) < 1000u && pPad != NULL) {
        SHORT ry   = pPad->sThumbRY;
        WORD  btns = pPad->wButtons;
        BOOL  busy = (ry > 16000 || ry < -16000 ||
                      (btns & (XINPUT_GAMEPAD_RIGHT_THUMB | XINPUT_GAMEPAD_LEFT_SHOULDER |
                               XINPUT_GAMEPAD_RIGHT_SHOULDER | XINPUT_GAMEPAD_BACK)) != 0u) ? TRUE : FALSE;
        if (busy || ctx == g_guideOwnerCtx) {
            g_guideOwnerCtx  = ctx;
            g_guideRightY    = (LONG)ry;
            g_guideButtons   = (LONG)btns;
            g_guideInputTick = GetTickCount();
        }
        /* Strip Right Stick Y & RS Click while Guide is open -> ZERO conflict with hud.xex or games! */
        pPad->sThumbRY = 0;
        pPad->wButtons = (WORD)(btns & ~XINPUT_GAMEPAD_RIGHT_THUMB);
    }
}

/* --- Hooks (NEVER touch CRT; native Xbox 360 controllers pass straight through!) --- */
static NTSTATUS Hook_XInputdReadState(DWORD dwDeviceContext, PDWORD pdwPacketNumber, PXINPUT_GAMEPAD pInputData, PBOOL pfUnk) {
    FN_XINPUTD_READ_STATE orig = (FN_XINPUTD_READ_STATE)(uintptr_t)g_detourReadState.trampoline;

    /*
     * CRITICAL: NEVER pass a synthetic virtual context (BT_VIRTUAL_CTX_BASE..+3) to real
     * xboxkrnl!XInputdReadState even after disconnect — xboxkrnl dereferences dwDeviceContext
     * as a kernel USB device handle and freezes immediately if given 0x10000008!
     */
    if (dwDeviceContext >= BT_VIRTUAL_CTX_BASE &&
        dwDeviceContext <  BT_VIRTUAL_CTX_BASE + BT360_MAX_VIRTUAL_PADS) {
        int            slot = (int)(dwDeviceContext - BT_VIRTUAL_CTX_BASE);
        KIRQL          oldIrql;
        XINPUT_GAMEPAD localState;
        DWORD          pktNum    = 0;
        BOOL           powerOff  = FALSE;
        uint8_t        offAddr[6];
        BOOL           isActive;
        uint8_t        userIdx   = 0;

        if (pInputData == NULL) {
            return (NTSTATUS)0xC000000DL; /* STATUS_INVALID_PARAMETER */
        }

        memset(&localState, 0, sizeof(localState));

        oldIrql  = KfAcquireSpinLock(&g_padLock);
        isActive = g_pads[slot].active;
        if (isActive) {
            localState = g_pads[slot].state;
            pktNum     = g_pads[slot].packetNumber;
            userIdx    = g_pads[slot].userIndex;
            if (g_pads[slot].guidePressed && !BtRemap_GetBypass()) {
                DWORD now = GetTickCount();
                if (!g_pads[slot].guideHeld) {
                    /* Open the Guide once per press, like a real 360 pad (holding no longer re-opens it) */
                    g_pads[slot].guideHeld     = TRUE;
                    g_pads[slot].lastGuideTick = now;
                    if (userIdx < 4u) g_pendingGuideMask |= 1u << userIdx;
                } else if (!g_pads[slot].guideOffSent && !g_pads[slot].isUsb &&
                           (now - g_pads[slot].lastGuideTick) >= 2500u) {
                    /* Long hold = "turn off controller": drop the Bluetooth link so the pad powers down */
                    g_pads[slot].guideOffSent = TRUE;
                    memcpy(offAddr, g_pads[slot].deviceId, 6u);
                    powerOff = TRUE;
                }
            } else {
                g_pads[slot].guideHeld    = FALSE;
                g_pads[slot].guideOffSent = FALSE;
            }
        }
        KfReleaseSpinLock(&g_padLock, oldIrql);

        if (!isActive) {
            /*
             * ZERO-FREEZE SILENT-PARK (retail 17559):
             * Keep returning STATUS_SUCCESS with neutral zeroed gamepad while the BT pad is off.
             * Neither XamUserBindDeviceCallback(disconnect=1) nor returning errors from XInputd/XamInput
             * is safe for synthetic virtual contexts on 17559 -> XAM triggers unhooked kernel teardown
             * and freezes the console. Silent-Park keeps the console 100% alive and reconnects instantly!
             */
            memset(pInputData, 0, sizeof(*pInputData));
            if (pdwPacketNumber != NULL) {
                *pdwPacketNumber = pktNum;
            }
            if (pfUnk != NULL) {
                *pfUnk = FALSE;
            }
            return STATUS_SUCCESS;
        }

        capture_and_strip_guide_audio(dwDeviceContext, &localState);
        *pInputData = localState;
        if (pdwPacketNumber != NULL) {
            *pdwPacketNumber = pktNum;
        }
        if (pfUnk != NULL) {
            *pfUnk = FALSE;
        }
        if (powerOff) {
            BtHost_QueuePadPowerOff(offAddr);
        }
        return STATUS_SUCCESS;
    }

    {
        NTSTATUS st = orig(dwDeviceContext, pdwPacketNumber, pInputData, pfUnk);
        if (NT_SUCCESS(st) && pInputData != NULL) {
            /* Non-destructive Guide Menu Overlay (inspired by xbox360-bluetooth):
             * When the Xbox Guide is open and a physical controller holds P1, allow any active
             * Bluetooth pad on P2..P4 to navigate the Guide seamlessly without overriding P1! */
            if (g_uiActive) {
                int   s;
                KIRQL oldIrql = KfAcquireSpinLock(&g_padLock);
                for (s = 0; s < (int)BT360_MAX_VIRTUAL_PADS; s++) {
                    if (g_pads[s].active && g_pads[s].userIndex > 0u) {
                        const XINPUT_GAMEPAD* bt = &g_pads[s].state;
                        WORD navBtns = (WORD)(bt->wButtons & (WORD)(0xFFFFu & ~(XINPUT_GAMEPAD_RIGHT_THUMB | BT360_XINPUT_GUIDE_BIT)));
                        pInputData->wButtons |= navBtns;
                        if (pInputData->sThumbLX > -8000 && pInputData->sThumbLX < 8000 &&
                            (bt->sThumbLX <= -8000 || bt->sThumbLX >= 8000)) {
                            pInputData->sThumbLX = bt->sThumbLX;
                        }
                        if (pInputData->sThumbLY > -8000 && pInputData->sThumbLY < 8000 &&
                            (bt->sThumbLY <= -8000 || bt->sThumbLY >= 8000)) {
                            pInputData->sThumbLY = bt->sThumbLY;
                        }
                    }
                }
                KfReleaseSpinLock(&g_padLock, oldIrql);
            }
            capture_and_strip_guide_audio(dwDeviceContext, pInputData);
        }
        return st;
    }
}

static VOID fill_virtual_caps(XINPUT_CAPABILITIES_EX_K* pCaps) {
    memset(pCaps, 0, sizeof(*pCaps));
    pCaps->Type                       = XINPUT_DEVTYPE_GAMEPAD;
    pCaps->SubType                    = XINPUT_DEVSUBTYPE_GAMEPAD;
    pCaps->Flags                      = 0;
    pCaps->Gamepad.wButtons           = 0xF3FFu;
    pCaps->Gamepad.bLeftTrigger       = 0xFFu;
    pCaps->Gamepad.bRightTrigger      = 0xFFu;
    pCaps->Gamepad.sThumbLX           = (SHORT)-64;
    pCaps->Gamepad.sThumbLY           = (SHORT)-64;
    pCaps->Gamepad.sThumbRX           = (SHORT)-64;
    pCaps->Gamepad.sThumbRY           = (SHORT)-64;
    pCaps->Vibration.wLeftMotorSpeed  = 0xFF00u;
    pCaps->Vibration.wRightMotorSpeed = 0xFF00u;
}

/* Match hiddriver360 (main.cpp:1330) & xbox360-bluetooth: call orig FIRST, override only if NOT_CONNECTED & active */
static DWORD Hook_XamInputGetCapabilitiesEx(DWORD unk, DWORD dwUserIndex, DWORD dwFlags, XINPUT_CAPABILITIES_EX_K* pCaps) {
    FN_XAM_INPUT_GET_CAPS_EX orig = (FN_XAM_INPUT_GET_CAPS_EX)(uintptr_t)g_detourGetCaps.trampoline;
    DWORD status = orig(unk, dwUserIndex, dwFlags, pCaps);
    DWORD u = dwUserIndex;
    KIRQL oldIrql;
    int   slot;

    if ((u & 0xFFu) == 0xFFu) u = 0u;
    if (pCaps == NULL || status != ERROR_DEVICE_NOT_CONNECTED || u >= 4u) {
        return status;
    }

    oldIrql = KfAcquireSpinLock(&g_padLock);
    slot = find_slot_by_user(u);
    KfReleaseSpinLock(&g_padLock, oldIrql);

    if (slot >= 0) {
        fill_virtual_caps(pCaps);
        return ERROR_SUCCESS;
    }
    return status;
}

/* Match hiddriver360 (main.cpp:1307) & xbox360-bluetooth: call orig FIRST, override only if NOT_CONNECTED & active */
static DWORD Hook_XamInputSetState(DWORD dwUserIndex, DWORD dwFlags, XINPUT_VIBRATION* pVib, BYTE bAmp, BYTE bFreq, BYTE bOff) {
    FN_XAM_INPUT_SET_STATE orig = (FN_XAM_INPUT_SET_STATE)(uintptr_t)g_detourSetState.trampoline;
    DWORD status = orig(dwUserIndex, dwFlags, pVib, bAmp, bFreq, bOff);
    DWORD u = dwUserIndex;
    KIRQL oldIrql;
    int   slot;

    if ((u & 0xFFu) == 0xFFu) u = 0u;
    if (status != ERROR_DEVICE_NOT_CONNECTED || u >= 4u) {
        return status;
    }

    oldIrql = KfAcquireSpinLock(&g_padLock);
    slot = find_slot_by_user(u);
    if (slot >= 0 && pVib != NULL) {
        uint8_t left  = (uint8_t)(pVib->wLeftMotorSpeed >> 8);
        uint8_t right = (uint8_t)(pVib->wRightMotorSpeed >> 8);
        if (g_pads[slot].rumbleLeft != left || g_pads[slot].rumbleRight != right) {
            g_pads[slot].rumbleLeft  = left;
            g_pads[slot].rumbleRight = right;
            g_pads[slot].rumbleDirty = TRUE;
        }
    }
    KfReleaseSpinLock(&g_padLock, oldIrql);

    return (slot >= 0) ? ERROR_SUCCESS : status;
}

/* Integrated UsbdSecPatch (InvoxiPlayGames): lets wired 3rd-party XInput USB controllers work natively with rumble */
static VOID apply_usbd_sec_patch(HANDLE hKrnl) {
    PVOID   pUsbdAuth = NULL;
    uint32_t* pCode;
    BOOL    isDevkit;
    WORD    build = (XboxKrnlVersion != NULL) ? XboxKrnlVersion->Build : 0;

    if (build >= 13604u && NT_SUCCESS(XexGetProcedureAddress(hKrnl, 745u, &pUsbdAuth)) && pUsbdAuth != NULL) {
        pCode = (uint32_t*)pUsbdAuth;
        pCode[0] = 0x38600001u; /* li r3, 1 */
        pCode[1] = 0x4E800020u; /* blr      */
        BtDetour_FlushRange(pCode, 2u);
        BtLog_Printf("USBDSEC: UsbdIsDeviceAuthenticated (%p) parcheado -> return TRUE.", pUsbdAuth);
    }

    isDevkit = (*(volatile uint32_t*)0x8010D334u == 0u) ? TRUE : FALSE;
    if (isDevkit && build >= 17489u) {
        uint32_t* wgc  = (uint32_t*)0x801341F4u;
        uint32_t* bind = (uint32_t*)0x801331F0u;
        *wgc  = 0x48000010u; /* b +0x10 */
        *bind = 0x60000000u; /* nop     */
        BtDetour_FlushRange(wgc, 1u);
        BtDetour_FlushRange(bind, 1u);
        BtLog_Printf("USBDSEC: WgcAddDevice/WgcBindToUser devkit 17489 parcheado.");
    } else if (!isDevkit && build == 17559u) {
        uint32_t* wgc = (uint32_t*)0x800F98E0u;
        /* Verify bne cr6, +0x10 (0x409A0010) or already patched (0x48000010) before writing */
        if (*wgc == 0x409A0010u || *wgc == 0x48000010u) {
            *wgc = 0x48000010u; /* b +0x10 */
            BtDetour_FlushRange(wgc, 1u);
            BtLog_Printf("USBDSEC: WgcAddDevice retail 17559 (0x800F98E0) parcheado (mandos XInput USB de terceros OK!).");
        } else {
            BtLog_Printf("USBDSEC WARN: Opcode inesperado en 0x800F98E0 (0x%08lX), omitiendo parche Wgc.", (unsigned long)*wgc);
        }
    }
}

/* --- Public API --- */
BOOL BtXInput_Init(VOID) {
    HANDLE hKrnl = NULL;
    HANDLE hXam  = NULL;
    PVOID  pReadState = NULL;
    PVOID  pGetCaps   = NULL;
    PVOID  pSetState  = NULL;

    memset(g_pads, 0, sizeof(g_pads));
    g_padLock = 0;

    if (!NT_SUCCESS(XexGetModuleHandle("xboxkrnl.exe", &hKrnl)) || hKrnl == NULL) {
        BtLog_Printf("XINPUT ERR: No se pudo obtener handle de xboxkrnl.exe");
        return FALSE;
    }
    if (!NT_SUCCESS(XexGetModuleHandle("xam.xex", &hXam)) || hXam == NULL) {
        BtLog_Printf("XINPUT ERR: No se pudo obtener handle de xam.xex");
        return FALSE;
    }

    /* A/B switch: an original 360 pad's ring sometimes kept blinking after a reconnect (2026-12-03);
     * the patch fakes USB auth, which that pad also goes through. */
    if (BtFile_Exists("\\Device\\Harddisk0\\Partition1\\bt360_nousbdsec.txt")) {
        BtLog_Printf("USBDSEC: parche omitido por Hdd1:\\bt360_nousbdsec.txt (mandos USB de terceros desactivados).");
    } else {
        apply_usbd_sec_patch(hKrnl);
    }

    XexGetProcedureAddress(hKrnl, 486u, &pReadState);
    XexGetProcedureAddress(hXam,  401u, (PVOID*)&g_fnXamInputGetState);
    XexGetProcedureAddress(hXam,  402u, &pSetState);
    XexGetProcedureAddress(hXam,  685u, &pGetCaps);
    XexGetProcedureAddress(hXam,  656u, (PVOID*)&g_fnXNotifyQueueUI);
    XexGetProcedureAddress(hXam,  748u, (PVOID*)&g_fnXamIsUIActive);
    XexGetProcedureAddress(hXam, 1286u, (PVOID*)&g_fnSendXenonBtn);

    g_fnUserBindDevice = locate_xam_bind_callback();

    BtLog_Printf("XINPUT: ReadState=%p GetCapsEx=%p SetState=%p XNotify=%p UIActive=%p Bind=%p",
                 pReadState, pGetCaps, pSetState,
                 (PVOID)(uintptr_t)g_fnXNotifyQueueUI,
                 (PVOID)(uintptr_t)g_fnXamIsUIActive,
                 (PVOID)(uintptr_t)g_fnUserBindDevice);

    if (pReadState == NULL || g_fnXamInputGetState == NULL || pGetCaps == NULL || pSetState == NULL || g_fnUserBindDevice == NULL) {
        BtLog_Printf("XINPUT ERR: Faltan simbolos requeridos; hooks desactivados por seguridad.");
        return FALSE;
    }

    if (!BtDetour_Install(&g_detourReadState, pReadState, (void*)(uintptr_t)Hook_XInputdReadState) ||
        !BtDetour_Install(&g_detourGetCaps,   pGetCaps,   (void*)(uintptr_t)Hook_XamInputGetCapabilitiesEx) ||
        !BtDetour_Install(&g_detourSetState,  pSetState,  (void*)(uintptr_t)Hook_XamInputSetState)) {
        BtLog_Printf("XINPUT ERR: Fallo instalacion de detours!");
        BtDetour_Remove(&g_detourSetState);
        BtDetour_Remove(&g_detourGetCaps);
        BtDetour_Remove(&g_detourReadState);
        return FALSE;
    }

    g_xinputReady = TRUE;
    {
        HANDLE thread = NULL;
        ULONG tid = 0;
        if (NT_SUCCESS(ExCreateThread(&thread, 0x8000u, &tid, XapiThreadStartup,
                                      ui_settings_thread, NULL, EX_CREATE_FLAG_SYSTEM | 0x10000000u)) && thread) {
            NtClose(thread);
        } else {
            BtLog_Printf("XINPUT: nao foi possivel iniciar a thread UI/config; hotkeys aguardam UI.");
        }
    }
    BtLog_Printf("XINPUT: 3 hooks instalados limpiamente (estilo hiddriver360: ReadState, GetCapabilitiesEx, SetState).");
    return TRUE;
}

int BtXInput_AttachSlot(uint8_t* outUserIndex) {
    int     slot = -1;
    int     i;
    uint8_t assignedUser = 0xFFu;
    DWORD   ctx;
    KIRQL   oldIrql;
    BOOL    physOccupied[4] = { FALSE, FALSE, FALSE, FALSE };

    if (!g_xinputReady || g_fnUserBindDevice == NULL) {
        return -1;
    }

    /* Fast path: reuse an already XAM-bound Silent-Park slot (zero XAM churn, zero freeze!) */
    oldIrql = KfAcquireSpinLock(&g_padLock);
    for (i = 0; i < (int)BT360_MAX_VIRTUAL_PADS; i++) {
        if (!g_pads[i].active && g_pads[i].xamBound && g_pads[i].userIndex < 4u) {
            uint8_t savedUser = g_pads[i].userIndex;
            DWORD   savedCtx  = g_pads[i].deviceContext;
            memset(&g_pads[i], 0, sizeof(g_pads[i]));
            g_pads[i].deviceContext = savedCtx;
            g_pads[i].userIndex     = savedUser;
            g_pads[i].batteryInfo   = BT360_BATT_UNKNOWN;
            g_pads[i].xamBound      = TRUE;
            g_pads[i].active        = TRUE;
            slot                    = i;
            assignedUser            = savedUser;
            break;
        }
    }
    KfReleaseSpinLock(&g_padLock, oldIrql);

    if (slot >= 0) {
        if (outUserIndex) {
            *outUserIndex = assignedUser;
        }
        BtLog_Printf("XINPUT: Reutilizando slot=%d (Silent-Park J%u, ctx=0x%08lX)",
                     slot, (unsigned)(assignedUser + 1u), (unsigned long)g_pads[slot].deviceContext);
        return slot;
    }

    /* Probe which user ports (0..3) ALREADY have a physical Xbox 360 controller so P1 is NEVER stolen */
    if (g_fnXamInputGetState != NULL) {
        DWORD u;
        for (u = 0; u < 4u; u++) {
            if (find_slot_by_user(u) < 0) {
                XINPUT_STATE st;
                memset(&st, 0, sizeof(st));
                if (g_fnXamInputGetState(u, 0u, &st) == ERROR_SUCCESS) {
                    physOccupied[u] = TRUE;
                }
            }
        }
    }

    for (i = 0; i < (int)BT360_MAX_VIRTUAL_PADS; i++) {
        if (!g_pads[i].active && !g_pads[i].xamBound) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return -1;
    }

    ctx = BT_VIRTUAL_CTX_BASE + (DWORD)slot;
    oldIrql = KfAcquireSpinLock(&g_padLock);
    memset(&g_pads[slot], 0, sizeof(g_pads[slot]));
    g_pads[slot].deviceContext = ctx;
    g_pads[slot].userIndex     = 0xFFu;
    g_pads[slot].batteryInfo   = BT360_BATT_UNKNOWN;
    g_pads[slot].xamBound      = TRUE;
    g_pads[slot].active        = TRUE;
    KfReleaseSpinLock(&g_padLock, oldIrql);

    g_fnUserBindDevice(BT_VIRTUAL_UID_BASE + (DWORD)slot, ctx, 0, FALSE, &assignedUser);

    if (assignedUser >= 4u || physOccupied[assignedUser]) {
        BtLog_Printf("XINPUT WARN: Puerto %u no disponible o reservado por mando fisico!",
                     (unsigned)assignedUser);
        oldIrql = KfAcquireSpinLock(&g_padLock);
        g_pads[slot].active   = FALSE;
        g_pads[slot].xamBound = FALSE;
        KfReleaseSpinLock(&g_padLock, oldIrql);
        /* never NULL as param 5: XamUserBindDeviceCallback writes the user there (froze the console) */
        g_fnUserBindDevice(BT_VIRTUAL_UID_BASE + (DWORD)slot, ctx, 0u, 1u, &assignedUser);
        return -1;
    }

    oldIrql = KfAcquireSpinLock(&g_padLock);
    g_pads[slot].userIndex = assignedUser;
    KfReleaseSpinLock(&g_padLock, oldIrql);

    if (outUserIndex) {
        *outUserIndex = assignedUser;
    }
    BtLog_Printf("XINPUT: Mando virtual slot=%d vinculado a Jugador %u (ctx=0x%08lX)",
                 slot, (unsigned)(assignedUser + 1u), (unsigned long)ctx);
    return slot;
}

VOID BtXInput_DetachSlot(int slot) {
    KIRQL   oldIrql;
    uint8_t savedUser;
    DWORD   savedCtx;

    if (slot < 0 || slot >= (int)BT360_MAX_VIRTUAL_PADS) {
        return;
    }

    oldIrql = KfAcquireSpinLock(&g_padLock);
    if (!g_pads[slot].active) {
        KfReleaseSpinLock(&g_padLock, oldIrql);
        return;
    }
    savedUser = g_pads[slot].userIndex;
    savedCtx  = g_pads[slot].deviceContext;
    /*
     * ZERO-FREEZE SILENT-PARK:
     * Keep xamBound=TRUE and userIndex parked with neutral zeroed state so XAM never triggers
     * its crashing kernel teardown on 17559, while active=FALSE lets BT360 Manager show the port
     * as disconnected and immediately reuse it on reconnect!
     */
    memset(&g_pads[slot], 0, sizeof(g_pads[slot]));
    g_pads[slot].deviceContext = savedCtx;
    g_pads[slot].userIndex     = savedUser;
    g_pads[slot].batteryInfo   = BT360_BATT_UNKNOWN;
    g_pads[slot].xamBound      = TRUE;
    g_pads[slot].active        = FALSE;
    KfReleaseSpinLock(&g_padLock, oldIrql);

    BtLog_Printf("XINPUT: Mando virtual slot=%d en Silent-Park J%u (ctx=0x%08lX, sin unbind XAM).",
                 slot, (unsigned)(savedUser + 1u), (unsigned long)savedCtx);
}

VOID BtXInput_SetSlotBattery(int slot, uint8_t batteryInfo) {
    KIRQL oldIrql;
    if (slot < 0 || slot >= (int)BT360_MAX_VIRTUAL_PADS) {
        return;
    }
    oldIrql = KfAcquireSpinLock(&g_padLock);
    if (g_pads[slot].active) {
        g_pads[slot].batteryInfo = batteryInfo;
    }
    KfReleaseSpinLock(&g_padLock, oldIrql);
}

VOID BtXInput_SetSlotMeta(int slot, const uint8_t deviceId[6], BOOL isUsb, uint8_t padType, const char* name) {
    KIRQL oldIrql;
    if (slot < 0 || slot >= (int)BT360_MAX_VIRTUAL_PADS) {
        return;
    }
    oldIrql = KfAcquireSpinLock(&g_padLock);
    if (g_pads[slot].active) {
        g_pads[slot].isUsb   = isUsb ? 1u : 0u;
        g_pads[slot].padType = padType;
        if (deviceId != NULL) {
            memcpy(g_pads[slot].deviceId, deviceId, 6u);
        } else {
            memset(g_pads[slot].deviceId, 0, 6u);
        }
        memset(g_pads[slot].name, 0, sizeof(g_pads[slot].name));
        if (name != NULL && name[0] != '\0') {
            size_t len = strlen(name);
            if (len >= BT360_IPC_NAME_LEN) len = BT360_IPC_NAME_LEN - 1u;
            memcpy(g_pads[slot].name, name, len);
        }
    }
    KfReleaseSpinLock(&g_padLock, oldIrql);
}

VOID BtXInput_UpdateState(int slot, const XINPUT_GAMEPAD* gamepad, BOOL guidePressed) {
    KIRQL          oldIrql;
    uint8_t        devId[6];
    XINPUT_GAMEPAD mapped;
    BOOL           mappedGuide = FALSE;

    if (slot < 0 || slot >= (int)BT360_MAX_VIRTUAL_PADS || gamepad == NULL) {
        return;
    }

    oldIrql = KfAcquireSpinLock(&g_padLock);
    if (!g_pads[slot].active) {
        KfReleaseSpinLock(&g_padLock, oldIrql);
        return;
    }
    memcpy(devId, g_pads[slot].deviceId, 6u);
    KfReleaseSpinLock(&g_padLock, oldIrql);

    /* O(1) remap (including Guide button!) before XInputdReadState */
    BtRemap_Apply(devId, gamepad, guidePressed, &mapped, &mappedGuide);

    oldIrql = KfAcquireSpinLock(&g_padLock);
    if (g_pads[slot].active) {
        g_pads[slot].rawState     = *gamepad;
        g_pads[slot].rawGuide     = guidePressed;
        g_pads[slot].state        = mapped;
        g_pads[slot].guidePressed = mappedGuide;
        g_pads[slot].packetNumber++;
    }
    KfReleaseSpinLock(&g_padLock, oldIrql);
}

VOID BtXInput_GetActivePorts(BT360_IPC_PORT_INFO outPorts[4]) {
    KIRQL oldIrql;
    int   i;

    if (outPorts == NULL) return;
    memset(outPorts, 0, sizeof(BT360_IPC_PORT_INFO) * 4u);
    for (i = 0; i < 4; i++) {
        outPorts[i].userIndex = (uint8_t)i;
    }

    oldIrql = KfAcquireSpinLock(&g_padLock);
    for (i = 0; i < (int)BT360_MAX_VIRTUAL_PADS; i++) {
        if (g_pads[i].active && g_pads[i].userIndex < 4u) {
            uint8_t u = g_pads[i].userIndex;
            outPorts[u].active      = 1u;
            outPorts[u].isUsb       = g_pads[i].isUsb;
            outPorts[u].padType     = g_pads[i].padType;
            outPorts[u].userIndex   = u;
            outPorts[u].batteryInfo = g_pads[i].batteryInfo;
            memcpy(outPorts[u].deviceId, g_pads[i].deviceId, 6u);
            memcpy(outPorts[u].name, g_pads[i].name, BT360_IPC_NAME_LEN);
        }
    }
    KfReleaseSpinLock(&g_padLock, oldIrql);

    for (i = 0; i < 4; i++) {
        if (outPorts[i].active) {
            outPorts[i].hasCustomRemap = (BtRemap_FindProfileIndex(outPorts[i].deviceId) >= 0) ? 1u : 0u;
        }
    }
}

BOOL BtXInput_GetRawPortState(DWORD userIndex, XINPUT_GAMEPAD* outRaw, XINPUT_GAMEPAD* outMapped) {
    KIRQL oldIrql;
    int   slot;

    if (userIndex >= 4u) return FALSE;

    oldIrql = KfAcquireSpinLock(&g_padLock);
    slot = find_slot_by_user(userIndex);
    if (slot >= 0) {
        if (outRaw != NULL) {
            *outRaw = g_pads[slot].rawState;
            if (g_pads[slot].rawGuide) outRaw->wButtons |= BT360_XINPUT_GUIDE_BIT;
        }
        if (outMapped != NULL) {
            *outMapped = g_pads[slot].state;
            if (g_pads[slot].guidePressed) outMapped->wButtons |= BT360_XINPUT_GUIDE_BIT;
        }
        KfReleaseSpinLock(&g_padLock, oldIrql);
        return TRUE;
    }
    KfReleaseSpinLock(&g_padLock, oldIrql);

    /* Fallback for native wired/wireless Xbox 360 controllers */
    if (g_fnXamInputGetState != NULL) {
        XINPUT_STATE st;
        memset(&st, 0, sizeof(st));
        if (g_fnXamInputGetState(userIndex, 0, &st) == ERROR_SUCCESS) {
            if (outRaw != NULL)    *outRaw    = st.Gamepad;
            if (outMapped != NULL) *outMapped = st.Gamepad;
            return TRUE;
        }
    }
    return FALSE;
}

BOOL BtXInput_TriggerTestRumble(DWORD userIndex, uint8_t left, uint8_t right, DWORD durationMs) {
    KIRQL oldIrql;
    int   slot;
    DWORD now = GetTickCount();

    if (userIndex >= 4u) return FALSE;
    if (durationMs < 100u)  durationMs = 100u;
    if (durationMs > 3000u) durationMs = 3000u;

    oldIrql = KfAcquireSpinLock(&g_padLock);
    slot = find_slot_by_user(userIndex);
    if (slot >= 0) {
        g_pads[slot].rumbleLeft        = left;
        g_pads[slot].rumbleRight       = right;
        g_pads[slot].rumbleDirty       = TRUE;
        g_pads[slot].testRumbleActive  = (left != 0u || right != 0u) ? TRUE : FALSE;
        g_pads[slot].testRumbleEndTick = now + durationMs;
        KfReleaseSpinLock(&g_padLock, oldIrql);
        return TRUE;
    }
    KfReleaseSpinLock(&g_padLock, oldIrql);

    /* Native Xbox 360 controller fallback via XamInputSetState trampoline */
    if (g_detourSetState.trampoline != NULL) {
        FN_XAM_INPUT_SET_STATE orig = (FN_XAM_INPUT_SET_STATE)(uintptr_t)g_detourSetState.trampoline;
        XINPUT_VIBRATION vib;
        vib.wLeftMotorSpeed  = (WORD)((WORD)left << 8);
        vib.wRightMotorSpeed = (WORD)((WORD)right << 8);
        return (orig(userIndex, 0, &vib, 0, 0, 0) == ERROR_SUCCESS) ? TRUE : FALSE;
    }
    return FALSE;
}

static VOID GuideDispatchThread(PVOID context) {
    DWORD mask = (DWORD)(uintptr_t)context;
    DWORD user;
    KIRQL irql;
    for (user = 0; user < 4u; user++) {
        if ((mask & (1u << user)) && g_fnSendXenonBtn) g_fnSendXenonBtn(user);
    }
    irql = KfAcquireSpinLock(&g_padLock);
    g_guideDispatchBusy = FALSE;
    KfReleaseSpinLock(&g_padLock, irql);
}

VOID BtXInput_TickGuide(VOID) {
    HANDLE thread = NULL;
    ULONG tid = 0;
    DWORD mask;
    NTSTATUS status;
    KIRQL irql = KfAcquireSpinLock(&g_padLock);
    mask = g_guideDispatchBusy ? 0u : g_pendingGuideMask;
    if (mask) {
        g_pendingGuideMask = 0u;
        g_guideDispatchBusy = TRUE;
    }
    KfReleaseSpinLock(&g_padLock, irql);
    if (!mask) return;
    status = ExCreateThread(&thread, 0x4000u, &tid, XapiThreadStartup,
                            GuideDispatchThread, (PVOID)(uintptr_t)mask, 0u);
    if (NT_SUCCESS(status) && thread) NtClose(thread);
    else {
        irql = KfAcquireSpinLock(&g_padLock);
        g_pendingGuideMask |= mask;
        g_guideDispatchBusy = FALSE;
        KfReleaseSpinLock(&g_padLock, irql);
    }
}

VOID BtXInput_TickTestRumble(VOID) {
    KIRQL oldIrql;
    DWORD now = GetTickCount();
    int   i;

    oldIrql = KfAcquireSpinLock(&g_padLock);
    for (i = 0; i < (int)BT360_MAX_VIRTUAL_PADS; i++) {
        if (g_pads[i].active && g_pads[i].testRumbleActive) {
            if ((int32_t)(now - g_pads[i].testRumbleEndTick) >= 0) {
                g_pads[i].testRumbleActive = FALSE;
                g_pads[i].rumbleLeft       = 0u;
                g_pads[i].rumbleRight      = 0u;
                g_pads[i].rumbleDirty      = TRUE;
            }
        }
    }
    KfReleaseSpinLock(&g_padLock, oldIrql);
}

BOOL BtXInput_ConsumeRumble(int slot, uint8_t* outLeft, uint8_t* outRight) {
    KIRQL oldIrql;
    BOOL  dirty = FALSE;
    if (slot < 0 || slot >= (int)BT360_MAX_VIRTUAL_PADS) {
        return FALSE;
    }
    oldIrql = KfAcquireSpinLock(&g_padLock);
    if (g_pads[slot].active && g_pads[slot].rumbleDirty) {
        if (outLeft)  *outLeft  = g_pads[slot].rumbleLeft;
        if (outRight) *outRight = g_pads[slot].rumbleRight;
        g_pads[slot].rumbleDirty = FALSE;
        dirty = TRUE;
    }
    KfReleaseSpinLock(&g_padLock, oldIrql);
    return dirty;
}

/*
 * Persistent static WCHAR ring + 1-shot title-process dispatcher:
 * On Xbox 360 retail 17559, xam!XNotifyQueueUI silently drops notifications called from
 * SYSTEM threads (KeGetCurrentProcessType() != 1). Spawning a tiny non-system thread
 * (CreationFlags = 0) guarantees the native Xbox 360 toast appears in Aurora & games!
 */
static WCHAR          g_notifyRing[8][96];
static volatile LONG  g_notifyRingIdx = 0;

static VOID XNotifyThreadProc(PVOID param) {
    const WCHAR* text = (const WCHAR*)param;
    if (g_fnXNotifyQueueUI != NULL && text != NULL) {
        g_fnXNotifyQueueUI(XNOTIFY_TYPE_PREFERRED_REVIEW, XUSER_INDEX_ANY, 2u, text, 0);
    }
}

static VOID dispatch_xnotify_safe(WCHAR* persistentText) {
    if (g_fnXNotifyQueueUI == NULL || persistentText == NULL) {
        return;
    }
    if (KeGetCurrentProcessType() == 1u) { /* PROC_USER (title context) */
        g_fnXNotifyQueueUI(XNOTIFY_TYPE_PREFERRED_REVIEW, XUSER_INDEX_ANY, 2u, persistentText, 0);
    } else {
        HANDLE   hThread = NULL;
        ULONG    tid     = 0;
        NTSTATUS st      = ExCreateThread(
            &hThread,
            0x4000u,
            &tid,
            XapiThreadStartup,
            XNotifyThreadProc,
            persistentText,
            0u /* 0 = Title/User process thread (NOT EX_CREATE_FLAG_SYSTEM!) */
        );
        if (NT_SUCCESS(st) && hThread != NULL) {
            NtClose(hThread);
        } else {
            g_fnXNotifyQueueUI(XNOTIFY_TYPE_PREFERRED_REVIEW, XUSER_INDEX_ANY, 2u, persistentText, 0);
        }
    }
}

VOID BtXInput_Notify(const WCHAR* message) {
    if (g_fnXNotifyQueueUI != NULL && message != NULL) {
        ULONG  idx = (ULONG)(InterlockedIncrement(&g_notifyRingIdx) - 1);
        WCHAR* dst = g_notifyRing[idx & 7u];
        size_t i;
        for (i = 0; i < 95u && message[i] != L'\0'; i++) {
            dst[i] = message[i];
        }
        dst[i] = L'\0';
        dispatch_xnotify_safe(dst);
    }
}

VOID BtXInput_NotifyAscii(const char* ascii) {
    if (g_fnXNotifyQueueUI != NULL && ascii != NULL) {
        ULONG  idx = (ULONG)(InterlockedIncrement(&g_notifyRingIdx) - 1);
        WCHAR* dst = g_notifyRing[idx & 7u];
        size_t i;
        for (i = 0; i < 95u && ascii[i] != '\0'; i++) {
            dst[i] = (WCHAR)(unsigned char)ascii[i];
        }
        dst[i] = L'\0';
        dispatch_xnotify_safe(dst);
    }
}

/* UI queries and file reads can wait inside XAM/filesystem. Never run them in BT's consumer. */
static VOID ui_settings_thread(PVOID context) {
    LARGE_INTEGER_K interval;
    (void)context;
    interval.QuadPart = -1000000LL; /* 100 ms */
    for (;;) {
        DWORD started = GetTickCount();
        BOOL open = (g_fnXamIsUIActive && g_fnXamIsUIActive()) ? TRUE : FALSE;
        KIRQL irql;
        BtLog_SlowStage("XAM UI (thread separada)", started);
        irql = KfAcquireSpinLock(&g_padLock);
        g_uiActive = open;
        g_uiPollTick = GetTickCount();
        KfReleaseSpinLock(&g_padLock, irql);
        KeDelayExecutionThread(0u, FALSE, &interval);
    }
}

/* Read only a cached UI snapshot and pre-mask Guide input; no XAM calls/file IO. */
static BOOL poll_guide_inputs(WORD* outButtons, SHORT* outRightY) {
    DWORD now    = GetTickCount();
    BOOL  uiOpen = g_uiActive && (DWORD)(now - g_uiPollTick) < 1000u;
    WORD  btns   = 0;
    SHORT ry     = 0;
    KIRQL oldIrql;
    int   i;

    if (!uiOpen) {
        g_guideRightY  = 0;
        g_guideButtons = 0;
        *outButtons    = 0;
        *outRightY     = 0;
        return FALSE;
    }

    if ((now - g_guideInputTick) < 250u) {
        btns = (WORD)g_guideButtons;
        ry   = (SHORT)g_guideRightY;
    }

    oldIrql = KfAcquireSpinLock(&g_padLock);
    for (i = 0; i < (int)BT360_MAX_VIRTUAL_PADS; i++) {
        if (g_pads[i].active) {
            btns |= g_pads[i].state.wButtons;
            if (g_pads[i].state.sThumbRY > 16000 || g_pads[i].state.sThumbRY < -16000) {
                ry = g_pads[i].state.sThumbRY;
            }
        }
    }
    KfReleaseSpinLock(&g_padLock, oldIrql);

    *outButtons = btns;
    *outRightY  = ry;
    return TRUE;
}

BOOL BtXInput_PollQuickScanCombo(VOID) {
    WORD  btns = 0;
    SHORT ry   = 0;
    DWORD now;
    const WORD MASK = (WORD)(XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER | XINPUT_GAMEPAD_BACK);

    /* Strictly gated on Xbox Guide being open -> ZERO accidental activation in games! */
    if (!poll_guide_inputs(&btns, &ry) || (btns & MASK) != MASK) {
        g_comboStartTick = 0;
        g_comboTriggered = FALSE;
        return FALSE;
    }

    now = GetTickCount();
    if (g_comboStartTick == 0u) {
        g_comboStartTick = now ? now : 1u;
        return FALSE;
    }

    if (!g_comboTriggered && (now - g_comboStartTick) >= 2000u) {
        g_comboTriggered = TRUE;
        return TRUE;
    }
    return FALSE;
}

int BtXInput_PollAudioHotkey(VOID) {
    WORD  btns = 0;
    SHORT ry   = 0;
    DWORD now;

    /* Guide-open-only control: Right Stick Up (+5%), Right Stick Down (-5%), RS Click (Mute) */
    if (!poll_guide_inputs(&btns, &ry)) {
        g_muteBtnHeld = FALSE;
        return 0;
    }

    now = GetTickCount();

    if ((btns & XINPUT_GAMEPAD_RIGHT_THUMB) != 0u) {
        if (!g_muteBtnHeld) {
            g_muteBtnHeld = TRUE;
            return 2; /* Toggle Mute */
        }
        return 0;
    }
    g_muteBtnHeld = FALSE;

    if (ry > 18000) {
        if ((now - g_volHotkeyLastTick) >= 180u) {
            g_volHotkeyLastTick = now;
            return 1; /* Volume Up */
        }
    } else if (ry < -18000) {
        if ((now - g_volHotkeyLastTick) >= 180u) {
            g_volHotkeyLastTick = now;
            return -1; /* Volume Down */
        }
    }
    return 0;
}
