#include "bt360_xinput.h"
#include "bt360_remap.h"
#include "bt360_hid_parse.h"
#include "btstack_hid_parser.h"
#include "bt360_detour.h"
#include "bt360_log.h"
#include "bt360_lang.h"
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

/* xboxkrnl decodes a device context as (class << 28) | index (classes 1/2/3/5 are real devices; class 1 =
 * the console's own wireless pads, index < 4). The old 0x10000005 posed as wireless pad #5 and froze the
 * console on any USB removal (H1/H2). Class 6 is rejected outright by every XInputd dispatcher (0xC0000001)
 * and XAM binds it fine (verified on retail 17559). */
#define BT_VIRTUAL_CTX_BASE    0x60000005u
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
    XINPUT_GAMEPAD parsedState;   /* last gamepad report, before Consumer keys are merged in */
    BOOL           parsedGuide;
    uint8_t        consumerKeys;  /* BT_CKEY_* held, from the pad's separate Consumer report */
    XINPUT_GAMEPAD rawState;      /* parsedState + Consumer keys: what the remap wizard and tester see */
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
    DWORD          lastUseTick;   /* last time the player pressed something (0 = just connected) */
    BOOL           lowBattSent;   /* low battery toast already shown for this connection */
} BT_VIRTUAL_PAD;

static BT_VIRTUAL_PAD g_pads[BT360_MAX_VIRTUAL_PADS];
static ULONG          g_padLock = 0;
static volatile ULONG g_virtualReads = 0; /* H1 trace: XAM reads of a virtual context */

ULONG BtXInput_VirtualReadCount(VOID) {
    return g_virtualReads;
}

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
static volatile DWORD          g_guideOwnerCtx      = 0;
static volatile LONG           g_guideRightY        = 0;
static volatile LONG           g_guideRightX        = 0;
static volatile LONG           g_guideButtons       = 0;
static volatile LONG           g_guideTriggers      = 0; /* bit 0 = LT, bit 1 = RT */
static volatile DWORD          g_guideInputTick     = 0;
static DWORD                   g_guideTrigNow       = 0; /* set by poll_guide_inputs, read by the hotkey polls */
static DWORD                   g_mixVolLastTick     = 0;
static DWORD                   g_comboStartTick     = 0;
static BOOL                    g_comboTriggered     = FALSE;
static DWORD                   g_volHotkeyLastTick  = 0;
static DWORD                   g_rsDownTick         = 0;     /* RS click held since (0 = up) */
static BOOL                    g_rsLongFired        = FALSE; /* this press already became play/pause */
static BOOL                    g_musicPauseReq      = FALSE; /* long RS press seen, for BtXInput_PollMusicHotkey */
static BOOL                    g_musFlickHeld       = FALSE; /* RS left/right already fired, wait for center */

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
    if (g_uiActive && pPad != NULL) {
        SHORT ry   = pPad->sThumbRY;
        SHORT rx   = pPad->sThumbRX;
        WORD  btns = pPad->wButtons;
        LONG  trig = ((pPad->bLeftTrigger > 100u) ? 1 : 0) | ((pPad->bRightTrigger > 100u) ? 2 : 0);
        BOOL  busy = (ry > 16000 || ry < -16000 || rx > 16000 || rx < -16000 || trig != 0 ||
                      (btns & (XINPUT_GAMEPAD_RIGHT_THUMB | XINPUT_GAMEPAD_LEFT_SHOULDER |
                               XINPUT_GAMEPAD_RIGHT_SHOULDER | XINPUT_GAMEPAD_BACK)) != 0u) ? TRUE : FALSE;
        if (busy || ctx == g_guideOwnerCtx) {
            g_guideOwnerCtx  = ctx;
            g_guideRightY    = (LONG)ry;
            g_guideRightX    = (LONG)rx;
            g_guideButtons   = (LONG)btns;
            g_guideTriggers  = trig;
            g_guideInputTick = GetTickCount();
        }
        /* Strip the Right Stick & RS Click while Guide is open -> ZERO conflict with hud.xex or games! */
        pPad->sThumbRY = 0;
        pPad->sThumbRX = 0;
        pPad->wButtons = (WORD)(btns & ~XINPUT_GAMEPAD_RIGHT_THUMB);
    }
}

/* --- Hooks (NEVER touch CRT; native Xbox 360 controllers pass straight through!) --- */
static NTSTATUS Hook_XInputdReadState(DWORD dwDeviceContext, PDWORD pdwPacketNumber, PXINPUT_GAMEPAD pInputData, PBOOL pfUnk) {
    FN_XINPUTD_READ_STATE orig = (FN_XINPUTD_READ_STATE)(uintptr_t)g_detourReadState.trampoline;

    /*
     * Virtual contexts (BT_VIRTUAL_CTX_BASE..+3) are served here; the kernel only knows real device
     * classes and would fail them (class 6 -> 0xC0000001).
     */
    if (dwDeviceContext >= BT_VIRTUAL_CTX_BASE &&
        dwDeviceContext <  BT_VIRTUAL_CTX_BASE + BT360_MAX_VIRTUAL_PADS) {
        int            slot = (int)(dwDeviceContext - BT_VIRTUAL_CTX_BASE);
        KIRQL          oldIrql;
        XINPUT_GAMEPAD localState;
        DWORD          pktNum    = 0;
        BOOL           fireGuide = FALSE;
        BOOL           powerOff  = FALSE;
        uint8_t        offAddr[6];
        BOOL           isActive;
        uint8_t        userIdx   = 0;

        if (pInputData == NULL) {
            return (NTSTATUS)0xC000000DL; /* STATUS_INVALID_PARAMETER */
        }
        g_virtualReads++;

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
                    fireGuide = TRUE;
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
        if (fireGuide && g_fnSendXenonBtn != NULL) {
            g_fnSendXenonBtn(userIdx);
        }
        if (powerOff) {
            Bt360Ipc_DisconnectDevice(offAddr);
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
    /* Not only NOT_CONNECTED: once XAM binds the virtual pad, its XInputdSetState hits the H1 guard and
     * comes back as success, so games' rumble never reached us (v3.2.5 regression) */
    if (u >= 4u) {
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

    return (slot >= 0 && status == ERROR_DEVICE_NOT_CONNECTED) ? ERROR_SUCCESS : status;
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

/*
 * XInputd guard: XAM passes our virtual context to other XInputd exports too (caps, state, notify...).
 * The kernel would fail them for class 6; every guarded export instead returns 0 (and virtual caps for
 * ord 485) so XAM treats the pad as healthy, and logs the first hit per export.
 * All args are integer registers (r3..r10), so forwarding 8 of them is transparent on PPC.
 */
typedef DWORD (*FN_XINPUTD_ANY)(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD);

/* Only the exports that ever received the virtual context in the logs (the 360 pad ring blink once blamed on
 * guarding all 24 also happens with the plugin disabled: it is not ours) */
static const WORD g_guardOrd[] = { 485u, 487u, 488u, 492u, 646u };
#define BT_GUARD_COUNT (sizeof(g_guardOrd) / sizeof(g_guardOrd[0]))
static BT_DETOUR      g_guardDetour[BT_GUARD_COUNT];
static volatile ULONG g_guardHitMask = 0;

/* What XInputdGetDeviceStats (ord 492) returns: the Guide draws the battery icon and lights the player's quadrant
 * of its ring from it. A wired pad has no icon, so a pad of unknown battery goes as wired. */
typedef struct _XINPUTD_DEVICE_STATS {
    DWORD batteryLevel;  /* 0..3 */
    DWORD batteryType;   /* 0 = show the level, 4 = wired */
    DWORD signal;        /* 0..3: brightness of the quadrant */
    DWORD deviceClass;   /* 0x10000000 wireless, 0x20000000 wired */
    DWORD padIndex;
    DWORD unk14;
    DWORD unk18;
} XINPUTD_DEVICE_STATS;
typedef char bt360_assert_stats[(sizeof(XINPUTD_DEVICE_STATS) == 0x1C) ? 1 : -1];

static VOID fill_virtual_stats(ULONG slot, XINPUTD_DEVICE_STATS* s) {
    KIRQL oldIrql;
    int   level;

    oldIrql     = KfAcquireSpinLock(&g_padLock);
    level       = (g_pads[slot].active && !g_pads[slot].isUsb) ? BtHid_BatteryLevel(g_pads[slot].batteryInfo) : -1;
    s->padIndex = g_pads[slot].userIndex;
    KfReleaseSpinLock(&g_padLock, oldIrql);

    s->batteryLevel = (level >= 0) ? (DWORD)level : 0u;
    s->batteryType  = (level >= 0) ? 0u : 4u;
    s->signal       = 3u;
    s->deviceClass  = (level >= 0) ? 0x10000000u : 0x20000000u;
    s->unk14        = 0u;
    s->unk18        = 0u;
}

static DWORD guard_call(ULONG idx, DWORD a, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h) {
    if (a >= BT_VIRTUAL_CTX_BASE && a < BT_VIRTUAL_CTX_BASE + BT360_MAX_VIRTUAL_PADS) {
        if ((g_guardHitMask & (1u << idx)) == 0u) {
            g_guardHitMask |= (1u << idx);
            BtLog_Printf("H1 GUARD: XInputd ord %u recibio contexto virtual 0x%08lX -> bloqueado",
                         (unsigned)g_guardOrd[idx], (unsigned long)a);
        }
        /* ord 485 XInputdGetCapabilities(ctx, pCaps): the caller reads the caps back, so hand it the same
         * virtual-gamepad caps the XAM GetCapabilitiesEx hook reports (returning garbage still froze) */
        if (g_guardOrd[idx] == 485u && b != 0u) {
            XINPUT_CAPABILITIES_EX_K caps;
            fill_virtual_caps(&caps);
            /* only the XINPUT_CAPABILITIES-sized prefix: the kernel struct may lack the EX tail */
            memcpy((void*)(uintptr_t)b, &caps, (size_t)((const BYTE*)&caps.unk1 - (const BYTE*)&caps));
        }
        /* ord 492 XInputdGetDeviceStats(ctx, type, stats, pUnk) */
        if (g_guardOrd[idx] == 492u && c != 0u) {
            fill_virtual_stats(a - BT_VIRTUAL_CTX_BASE, (XINPUTD_DEVICE_STATS*)(uintptr_t)c);
        }
        return 0u;
    }
    return ((FN_XINPUTD_ANY)(uintptr_t)g_guardDetour[idx].trampoline)(a, b, c, d, e, f, g, h);
}

#define BT_GUARD_FN(i) \
    static DWORD Guard_##i(DWORD a, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h) { \
        return guard_call(i##u, a, b, c, d, e, f, g, h); \
    }
BT_GUARD_FN(0)  BT_GUARD_FN(1)  BT_GUARD_FN(2)  BT_GUARD_FN(3)  BT_GUARD_FN(4)

static FN_XINPUTD_ANY const g_guardFn[BT_GUARD_COUNT] = { Guard_0, Guard_1, Guard_2, Guard_3, Guard_4 };

/* Called by the worker 60 s after boot (not at init): if a guard ever broke a kernel export, the console
 * would still reach Aurora and its FTP in time to replace the plugin. */
VOID BtXInput_InstallGuards(VOID) {
    HANDLE hKrnl = NULL;
    ULONG  i, k, ok = 0;
    if (!g_xinputReady || !NT_SUCCESS(XexGetModuleHandle("xboxkrnl.exe", &hKrnl)) || hKrnl == NULL) {
        return;
    }
    if (BtFile_Exists("\\Device\\Harddisk0\\Partition1\\bt360_noguard.txt")) {
        BtLog_Printf("H1 GUARD: omitido por Hdd1:\\bt360_noguard.txt");
        return;
    }
    for (i = 0; i < BT_GUARD_COUNT; i++) {
        PVOID          p = NULL;
        const uint32_t* w;
        BOOL           tooShort = FALSE;
        if (!NT_SUCCESS(XexGetProcedureAddress(hKrnl, g_guardOrd[i], &p)) || p == NULL) {
            continue;
        }
        w = (const uint32_t*)p;
        /* Stub that is just "b impl" (r3 untouched): guard the implementation instead */
        if ((w[0] & 0xFC000003u) == 0x48000000u) {
            int32_t disp = (int32_t)(w[0] & 0x03FFFFFCu);
            if (disp & 0x02000000) {
                disp |= (int32_t)0xFC000000u;
            }
            p = (PVOID)(uintptr_t)((int32_t)(uintptr_t)p + disp);
            w = (const uint32_t*)p;
            BtLog_Printf("H1 GUARD: ord %u es un salto -> protegiendo destino %p", (unsigned)g_guardOrd[i], p);
        }
        /* The 16-byte patch must stay inside the function: skip stubs that return or jump away early */
        for (k = 0; k < 3u; k++) {
            if (w[k] == 0x4E800020u || w[k] == 0x4E800420u || (w[k] & 0xFC000001u) == 0x48000000u) {
                tooShort = TRUE;
            }
        }
        if (tooShort) {
            BtLog_Printf("H1 GUARD: ord %u omitido (corta: %08lX %08lX %08lX %08lX)", (unsigned)g_guardOrd[i],
                         (unsigned long)w[0], (unsigned long)w[1], (unsigned long)w[2], (unsigned long)w[3]);
            continue;
        }
        if (BtDetour_Install(&g_guardDetour[i], p, (void*)(uintptr_t)g_guardFn[i])) {
            ok++;
        }
    }
    BtLog_Printf("H1 GUARD: %lu/%lu funciones XInputd protegidas contra el contexto virtual.",
                 (unsigned long)ok, (unsigned long)BT_GUARD_COUNT);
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
    BtLog_Printf("XINPUT: contexto virtual base=0x%08lX", (unsigned long)BT_VIRTUAL_CTX_BASE);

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

BOOL BtXInput_AnyXamBound(VOID) {
    int i;
    for (i = 0; i < (int)BT360_MAX_VIRTUAL_PADS; i++) {
        if (g_pads[i].xamBound) return TRUE;
    }
    return FALSE;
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

/* Merge the Consumer keys into the gamepad state, remap it and publish it to XInputdReadState */
static VOID publish_state(int slot, const uint8_t devId[6], const XINPUT_GAMEPAD* gamepad, BOOL guidePressed, uint8_t keys) {
    KIRQL          oldIrql;
    XINPUT_GAMEPAD raw = *gamepad;
    XINPUT_GAMEPAD mapped;
    BOOL           rawGuide    = guidePressed;
    BOOL           mappedGuide = FALSE;

    if (keys & BT_CKEY_HOME) rawGuide = TRUE;
    if (keys & BT_CKEY_BACK) raw.wButtons |= XINPUT_GAMEPAD_BACK;
    if (keys & BT_CKEY_MENU) raw.wButtons |= XINPUT_GAMEPAD_START;

    /* O(1) remap (including Guide button!) before XInputdReadState */
    BtRemap_Apply(devId, &raw, rawGuide, &mapped, &mappedGuide);

    oldIrql = KfAcquireSpinLock(&g_padLock);
    if (g_pads[slot].active) {
        g_pads[slot].rawState     = raw;
        g_pads[slot].rawGuide     = rawGuide;
        g_pads[slot].state        = mapped;
        g_pads[slot].guidePressed = mappedGuide;
        g_pads[slot].packetNumber++;
        if (BtHid_PadInUse(&raw, rawGuide)) g_pads[slot].lastUseTick = GetTickCount() | 1u;
    }
    KfReleaseSpinLock(&g_padLock, oldIrql);
}

VOID BtXInput_UpdateState(int slot, const XINPUT_GAMEPAD* gamepad, BOOL guidePressed) {
    KIRQL   oldIrql;
    uint8_t devId[6];
    uint8_t keys;

    if (slot < 0 || slot >= (int)BT360_MAX_VIRTUAL_PADS || gamepad == NULL) {
        return;
    }

    oldIrql = KfAcquireSpinLock(&g_padLock);
    if (!g_pads[slot].active) {
        KfReleaseSpinLock(&g_padLock, oldIrql);
        return;
    }
    memcpy(devId, g_pads[slot].deviceId, 6u);
    g_pads[slot].parsedState = *gamepad;
    g_pads[slot].parsedGuide = guidePressed;
    keys = g_pads[slot].consumerKeys;
    KfReleaseSpinLock(&g_padLock, oldIrql);

    publish_state(slot, devId, gamepad, guidePressed, keys);
}

VOID BtXInput_SetConsumerKeys(int slot, uint8_t keys) {
    KIRQL          oldIrql;
    uint8_t        devId[6];
    XINPUT_GAMEPAD gp;
    BOOL           guide;

    if (slot < 0 || slot >= (int)BT360_MAX_VIRTUAL_PADS || keys == BT_CKEY_ABSENT) {
        return;
    }

    oldIrql = KfAcquireSpinLock(&g_padLock);
    if (!g_pads[slot].active || g_pads[slot].consumerKeys == keys) {
        KfReleaseSpinLock(&g_padLock, oldIrql);
        return;
    }
    g_pads[slot].consumerKeys = keys;
    memcpy(devId, g_pads[slot].deviceId, 6u);
    gp    = g_pads[slot].parsedState;
    guide = g_pads[slot].parsedGuide;
    KfReleaseSpinLock(&g_padLock, oldIrql);

    /* The pad sends no gamepad report for a Consumer key, so republish the last one with the key merged */
    publish_state(slot, devId, &gp, guide, keys);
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

/* --- Raw HID capture (IPC ordinal 26): one port at a time, only while the Manager keeps polling it --- */
#define BT_CAP_ARM_MS 3000u
static BT360_IPC_RAW_CAPTURE g_cap;
static volatile int          g_capSlot    = -1;
static volatile DWORD        g_capArmTick = 0;
static ULONG                 g_capLock    = 0;

VOID BtXInput_CaptureReport(int slot, const uint8_t* report, uint16_t len, const uint8_t* desc, uint16_t descLen) {
    KIRQL oldIrql;
    int   i, hit = -1, freeIdx = -1;

    if (slot < 0 || slot != g_capSlot || report == NULL || len == 0u || GetTickCount() - g_capArmTick > BT_CAP_ARM_MS) {
        return;
    }
    oldIrql = KfAcquireSpinLock(&g_capLock);
    if (slot == g_capSlot) {
        if (g_cap.descLen == 0u && desc != NULL && descLen != 0u) {
            g_cap.descLen = descLen;
            memcpy(g_cap.desc, desc, (descLen < BT360_CAP_DESC_MAX) ? descLen : BT360_CAP_DESC_MAX);
            g_cap.hasReportIds = btstack_hid_report_id_declared(desc, descLen) ? 1u : 0u;
        } else if (g_cap.descLen == 0u) {
            g_cap.hasReportIds = 1u; /* no descriptor (Android-mode pads): byte 0 is usually the report ID */
        }
        if (!g_cap.hasReportIds) {
            hit = 0;
        } else {
            for (i = 0; i < (int)BT360_CAP_REPORTS; i++) {
                if (!g_cap.reports[i].used) {
                    if (freeIdx < 0) freeIdx = i;
                } else if (g_cap.reports[i].data[0] == report[0]) {
                    hit = i;
                    break;
                }
            }
            if (hit < 0) hit = freeIdx; /* more IDs than entries: the first ones win */
        }
        if (hit >= 0) {
            BT360_IPC_RAW_REPORT* e = &g_cap.reports[hit];
            e->used = 1u;
            e->len  = (uint8_t)((len < BT360_CAP_REPORT_MAX) ? len : BT360_CAP_REPORT_MAX);
            memcpy(e->data, report, e->len);
            e->count++;
        }
    }
    KfReleaseSpinLock(&g_capLock, oldIrql);
}

BOOL BtXInput_GetRawCapture(DWORD userIndex, BT360_IPC_RAW_CAPTURE* out) {
    KIRQL   oldIrql;
    int     slot;
    uint8_t isUsb = 0, padType = 0, devId[6];
    char    name[BT360_IPC_NAME_LEN];

    if (userIndex >= 4u || out == NULL) return FALSE;
    oldIrql = KfAcquireSpinLock(&g_padLock);
    slot = find_slot_by_user(userIndex);
    if (slot >= 0) {
        isUsb   = g_pads[slot].isUsb;
        padType = g_pads[slot].padType;
        memcpy(devId, g_pads[slot].deviceId, 6u);
        memcpy(name, g_pads[slot].name, sizeof(name));
    }
    KfReleaseSpinLock(&g_padLock, oldIrql);
    if (slot < 0) return FALSE;

    oldIrql = KfAcquireSpinLock(&g_capLock);
    if (slot != g_capSlot || GetTickCount() - g_capArmTick > BT_CAP_ARM_MS ||
        memcmp(devId, g_cap.deviceId, 6u) != 0) { /* another port, another pad, or a new session: start over */
        memset(&g_cap, 0, sizeof(g_cap));
        g_capSlot     = slot;
        g_cap.isUsb   = isUsb;
        g_cap.padType = padType;
        memcpy(g_cap.deviceId, devId, 6u);
        memcpy(g_cap.name, name, sizeof(name));
    }
    g_capArmTick     = GetTickCount() | 1u;
    g_cap.structSize = sizeof(g_cap);
    memcpy(out, &g_cap, sizeof(g_cap));
    KfReleaseSpinLock(&g_capLock, oldIrql);
    return TRUE;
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

/* Like an original pad: one low battery notice per connection, and off after 15 minutes without use */
#define BT_LOW_BATTERY_PCT 15u
#define BT_IDLE_OFF_MS     (15u * 60u * 1000u)
VOID BtXInput_TickPower(VOID) {
    static DWORD lastTick = 0;
    DWORD now = GetTickCount();
    int   i;

    if (now - lastTick < 1000u) return;
    lastTick = now;
    for (i = 0; i < (int)BT360_MAX_VIRTUAL_PADS; i++) {
        BT_VIRTUAL_PAD* p = &g_pads[i];
        KIRQL   oldIrql;
        uint8_t addr[6], batt = 0;
        char    name[BT360_IPC_NAME_LEN];
        BOOL    low = FALSE, off = FALSE;

        oldIrql = KfAcquireSpinLock(&g_padLock);
        if (p->active && !p->isUsb) {
            memcpy(addr, p->deviceId, 6u);
            memcpy(name, p->name, sizeof(name));
            batt = p->batteryInfo;
            /* unknown and charging both have the top bit set; 0 is what pads without a real gauge send */
            if (!p->lowBattSent && batt > 0u && batt < BT_LOW_BATTERY_PCT) {
                p->lowBattSent = TRUE;
                low = TRUE;
            }
            /* a held button may send no new report: look at the state too */
            if (p->lastUseTick == 0u || BtHid_PadInUse(&p->rawState, p->rawGuide)) {
                p->lastUseTick = now | 1u;
            } else if ((int32_t)(now - p->lastUseTick) >= (int32_t)BT_IDLE_OFF_MS) {
                p->lastUseTick = now | 1u; /* asked once; again in 15 min if it is still there */
                off = TRUE;
            }
        }
        KfReleaseSpinLock(&g_padLock, oldIrql);

        if (low) {
            BtLog_Printf("XINPUT: bateria baja '%s' (%u%%)", name, (unsigned)batt);
            BtLang_Notify(BL_BATTERY_LOW, name[0] ? name : BtHid_PadTypeName((BT360_PAD_TYPE)p->padType), (unsigned)batt);
        }
        if (off) {
            BtLog_Printf("XINPUT: '%s' 15 min sin uso -> apagado", name);
            Bt360Ipc_DisconnectDevice(addr);
        }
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

/* Update g_uiActive via XamIsUIActive (ord 748) and collect pre-mask Guide inputs (virtual + native!) */
static BOOL poll_guide_inputs(WORD* outButtons, SHORT* outRightY, SHORT* outRightX) {
    BOOL  uiOpen = (g_fnXamIsUIActive != NULL && g_fnXamIsUIActive()) ? TRUE : FALSE;
    DWORD now    = GetTickCount();
    WORD  btns   = 0;
    SHORT ry     = 0;
    SHORT rx     = 0;
    KIRQL oldIrql;
    int   i;

    g_uiActive = uiOpen;
    g_guideTrigNow = 0;
    if (!uiOpen) {
        g_guideRightY   = 0;
        g_guideRightX   = 0;
        g_guideButtons  = 0;
        g_guideTriggers = 0;
        *outButtons     = 0;
        *outRightY      = 0;
        *outRightX      = 0;
        return FALSE;
    }

    if ((now - g_guideInputTick) < 250u) {
        btns = (WORD)g_guideButtons;
        ry   = (SHORT)g_guideRightY;
        rx   = (SHORT)g_guideRightX;
        g_guideTrigNow = (DWORD)g_guideTriggers;
    }

    oldIrql = KfAcquireSpinLock(&g_padLock);
    for (i = 0; i < (int)BT360_MAX_VIRTUAL_PADS; i++) {
        if (g_pads[i].active) {
            btns |= g_pads[i].state.wButtons;
            if (g_pads[i].state.bLeftTrigger > 100u)  g_guideTrigNow |= 1u;
            if (g_pads[i].state.bRightTrigger > 100u) g_guideTrigNow |= 2u;
            if (g_pads[i].state.sThumbRY > 16000 || g_pads[i].state.sThumbRY < -16000) {
                ry = g_pads[i].state.sThumbRY;
            }
            if (g_pads[i].state.sThumbRX > 16000 || g_pads[i].state.sThumbRX < -16000) {
                rx = g_pads[i].state.sThumbRX;
            }
        }
    }
    KfReleaseSpinLock(&g_padLock, oldIrql);

    *outButtons = btns;
    *outRightY  = ry;
    *outRightX  = rx;
    return TRUE;
}

BOOL BtXInput_PollQuickScanCombo(VOID) {
    WORD  btns = 0;
    SHORT ry   = 0;
    SHORT rx   = 0;
    DWORD now;
    const WORD MASK = (WORD)(XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER | XINPUT_GAMEPAD_BACK);

    /* Strictly gated on Xbox Guide being open -> ZERO accidental activation in games! */
    if (!poll_guide_inputs(&btns, &ry, &rx) || (btns & MASK) != MASK) {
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
    SHORT rx   = 0;
    DWORD now;

    /* Guide-open-only control: Right Stick Up (+5%), Right Stick Down (-5%),
     * RS Click tap (music play/pause, picked up by BtXInput_PollMusicHotkey), RS Click held 0.7 s (Mute) */
    if (!poll_guide_inputs(&btns, &ry, &rx)) {
        g_rsDownTick  = 0;
        g_rsLongFired = FALSE;
        return 0;
    }

    now = GetTickCount();

    if ((btns & XINPUT_GAMEPAD_RIGHT_THUMB) != 0u) {
        if (g_rsDownTick == 0u) {
            g_rsDownTick = now ? now : 1u;
        } else if (!g_rsLongFired && (now - g_rsDownTick) >= 700u) {
            g_rsLongFired = TRUE;
            return 2; /* Toggle Mute while still held, so the user knows when to let go */
        }
        return 0;
    }
    if (g_rsDownTick != 0u) {
        if (!g_rsLongFired) g_musicPauseReq = TRUE; /* tap = play/pause, on release so a hold can mean mute */
        g_rsDownTick  = 0;
        g_rsLongFired = FALSE;
    }

    if (g_guideTrigNow != 0u) {
        return 0; /* LT / RT + stick up/down is the game / music volume (BtXInput_PollMusicHotkey) */
    }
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

DWORD BtXInput_PollMusicHotkey(VOID) {
    WORD  btns = 0;
    SHORT ry   = 0;
    SHORT rx   = 0;

    if (g_musicPauseReq) {
        g_musicPauseReq = FALSE;
        return BT360_MUSIC_PAUSE;
    }
    if (!poll_guide_inputs(&btns, &ry, &rx)) {
        g_musFlickHeld = FALSE;
        return 0;
    }
    /* LT held: game volume, RT held: music volume (stick up/down, one step every 180 ms) */
    if (g_guideTrigNow != 0u && (ry > 18000 || ry < -18000)) {
        DWORD now = GetTickCount();
        if ((now - g_mixVolLastTick) < 180u) return 0;
        g_mixVolLastTick = now;
        if ((g_guideTrigNow & 1u) != 0u) return (ry > 0) ? BT360_MUSIC_GAME_VOL_UP : BT360_MUSIC_GAME_VOL_DOWN;
        return (ry > 0) ? BT360_MUSIC_VOL_UP : BT360_MUSIC_VOL_DOWN;
    }
    /* One command per flick; a mostly vertical push stays a volume step */
    if ((rx > 24000 || rx < -24000) && ry < 12000 && ry > -12000) {
        if (g_musFlickHeld) return 0;
        g_musFlickHeld = TRUE;
        return (rx > 0) ? BT360_MUSIC_NEXT : BT360_MUSIC_PREV;
    }
    if (rx < 8000 && rx > -8000) {
        g_musFlickHeld = FALSE;
    }
    return 0;
}
