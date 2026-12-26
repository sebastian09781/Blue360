#include <xtl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include "ui_d3d9.h"
#include "ui_sfx.h"
#include "lang.h"
#include "updater.h"
#include "installer.h"
#include "hid_const.h"
#include "aurora_assets.h"
#include "../src/bt360_ipc.h"

/* Kernel dynamic resolver exports (xboxkrnl.lib) */
typedef long NTSTATUS_M;
#define NT_OK(s) (((NTSTATUS_M)(s)) >= 0)
extern NTSTATUS_M XexGetModuleHandle(const char* ModuleName, PHANDLE ModuleHandle);
extern NTSTATUS_M XexGetProcedureAddress(HANDLE ModuleHandle, ULONG Ordinal, PVOID* Address);

/* Dynamic IPC function pointer table (resolved at runtime from bt360.xex @1..@24) */
typedef BOOL  (*PFN_GET_STATUS)(BT360_IPC_STATUS*);
typedef BOOL  (*PFN_START_SCAN)(DWORD);
typedef BOOL  (*PFN_STOP_SCAN)(VOID);
typedef BOOL  (*PFN_GET_DEVICES)(BT360_IPC_DEVICE*, DWORD, DWORD*);
typedef BOOL  (*PFN_CONNECT_DEV)(const BYTE[6], BYTE);
typedef BOOL  (*PFN_DISCONNECT_DEV)(const BYTE[6]);
typedef BOOL  (*PFN_FORGET_DEV)(const BYTE[6]);
typedef DWORD (*PFN_GET_VOLUME)(VOID);
typedef BOOL  (*PFN_SET_VOLUME)(DWORD);
typedef BOOL  (*PFN_GET_PORTS)(BT360_IPC_PORT_INFO[4]);
typedef BOOL  (*PFN_TEST_RUMBLE)(DWORD, BYTE, BYTE, DWORD);
typedef BOOL  (*PFN_GET_REMAP)(const BYTE[6], BT360_REMAP_PROFILE*);
typedef BOOL  (*PFN_SET_REMAP)(const BT360_REMAP_PROFILE*);
typedef BOOL  (*PFN_RESET_REMAP)(const BYTE[6]);
typedef BOOL  (*PFN_APPLY_PRESET)(const BYTE[6], BYTE, DWORD);
typedef BOOL  (*PFN_SET_BYPASS)(BOOL);
typedef BOOL  (*PFN_GET_RAW_STATE)(DWORD, XINPUT_GAMEPAD*, XINPUT_GAMEPAD*);
typedef BOOL  (*PFN_GET_AUDIO_STATUS)(BT360_IPC_AUDIO_STATUS*);
typedef BOOL  (*PFN_CONNECT_AUDIO)(const BYTE[6]);
typedef BOOL  (*PFN_DISCONNECT_AUDIO)(VOID);
typedef BOOL  (*PFN_SET_MUTE)(BOOL);
typedef BOOL  (*PFN_SET_CAPTURE)(BOOL);
typedef BOOL  (*PFN_PLAY_TONE)(VOID);
typedef BOOL  (*PFN_GET_USB_DIAG)(BT360_IPC_USB_DIAG*);
typedef BOOL  (*PFN_GET_RAW_CAPTURE)(DWORD, BT360_IPC_RAW_CAPTURE*);
typedef BOOL  (*PFN_MUSIC_CMD)(DWORD);
typedef BOOL  (*PFN_MUSIC_STATUS)(BT360_IPC_MUSIC_STATUS*);
typedef BOOL  (*PFN_GET_VERSION)(char*, DWORD);

typedef struct _BT360_IPC_API {
    BOOL                 loaded;
    PFN_GET_STATUS       GetStatus;
    PFN_START_SCAN       StartScan;
    PFN_STOP_SCAN        StopScan;
    PFN_GET_DEVICES      GetDiscovered;
    PFN_GET_DEVICES      GetPaired;
    PFN_CONNECT_DEV      ConnectDevice;
    PFN_DISCONNECT_DEV   DisconnectDevice;
    PFN_FORGET_DEV       ForgetDevice;
    PFN_GET_VOLUME       GetVolume;
    PFN_SET_VOLUME       SetVolume;
    PFN_GET_PORTS        GetActivePorts;
    PFN_TEST_RUMBLE      TestRumble;
    PFN_GET_REMAP        GetRemapProfile;
    PFN_SET_REMAP        SetRemapProfile;
    PFN_RESET_REMAP      ResetRemapProfile;
    PFN_APPLY_PRESET     ApplyRemapPreset;
    PFN_SET_BYPASS       SetRemapBypass;
    PFN_GET_RAW_STATE    GetRawPortState;
    PFN_GET_AUDIO_STATUS GetAudioStatus;
    PFN_CONNECT_AUDIO    ConnectAudio;
    PFN_DISCONNECT_AUDIO DisconnectAudio;
    PFN_SET_MUTE         SetMute;
    PFN_SET_CAPTURE      SetAudioCapture;
    PFN_PLAY_TONE        PlayTestTone;
    PFN_GET_USB_DIAG     GetUsbDiag;   /* NULL on plugins older than v3.2.5 */
    PFN_GET_RAW_CAPTURE  GetRawCapture; /* NULL on plugins older than v3.3.0 */
    PFN_MUSIC_CMD        MusicCommand;  /* NULL on plugins without the music prototype */
    PFN_MUSIC_STATUS     MusicGetStatus;
    PFN_GET_VERSION      GetVersion;    /* NULL on plugins older than v3.4.1 */
} BT360_IPC_API;

static BT360_IPC_API g_ipc;
static char g_pluginVer[16];            /* loaded plugin's version, "<3.4.1" when it cannot tell */
static BT360_IPC_USB_DIAG g_usbDiag;
static BT360_IPC_MUSIC_STATUS g_music;

/*
 * Authentic Xbox 360 System Settings ("Configuración de Bluetooth") palette.
 * Matched 1:1 to retail Xbox 360 System Settings (Console Settings / Storage Devices / Clock):
 * 3-band silver-grey horizon backdrop, pure white->ivory left panel, matte slate-grey right
 * panel, Xbox Green gradient focus bar (#189900 -> #007600).
 */
typedef struct _X360_THEME {
    DWORD bgTop;
    DWORD bgMid;
    DWORD bgBot;
    DWORD headerText;
    DWORD headerSub;
    DWORD leftTop;
    DWORD leftBot;
    DWORD rightTop;
    DWORD rightBot;
    DWORD ruleCol;
    DWORD rowText;
    DWORD rowSub;
    DWORD focusTop;
    DWORD focusBot;
    DWORD focusText;
    DWORD rightText;
    DWORD rightSub;
    DWORD trackBg;
    DWORD badgeBg;
    DWORD modalBg;
    DWORD modalText;
    DWORD modalSub;
} X360_THEME;

static const X360_THEME g_theme = {
    0xFF484C50u, 0xFFA8ADB0u, 0xFF787D82u,
    0xFFFFFFFFu, 0xFFE6EAEEu,
    0xFFFFFFFFu, 0xFFE2E6E9u,
    0xFF92989Du, 0xFF6B7075u,
    0xFFC4CACDu, 0xFF24292Eu, 0xFF5A636Bu,
    0xFF189900u, 0xFF007600u, 0xFFFFFFFFu,
    0xFFFFFFFFu, 0xFFE8ECF0u,
    0xFF5A6066u, 0xFFDADFE3u,
    0xF8F4F6F8u, 0xFF24292Eu, 0xFF4E565Eu
};

static BOOL g_sfxEnabled = TRUE;
#define T (&g_theme)

#define XCOL_GREEN  0xFF008A00u
#define XCOL_LIME   0xFF5DC21Eu
#define XCOL_RED    0xFFD93838u
#define XCOL_BLUE   0xFF1F7AE0u
#define XCOL_AMBER  0xFFE5A00Du

/* Authentic Xbox 360 System Settings centered geometry on 1280x720 */
#define HEADER_X    110.0f
#define PANEL_X     180.0f
#define PANEL_Y     114.0f
#define PANEL_W     920.0f
#define PANEL_H     486.0f
#define LEFT_W      460.0f
#define RIGHT_X     (PANEL_X + LEFT_W)
#define RIGHT_W     (PANEL_W - LEFT_W)
#define ROW_H       48.0f
#define DEV_ROW_H   88.0f
#define DEV_VIS     5
#define LEGEND_Y    646.0f

typedef enum _BT360_SCREEN {
    SCREEN_ROOT = 0,
    SCREEN_DEVICES,
    SCREEN_AUDIO,
    SCREEN_PADS,
    SCREEN_REMAP,
    SCREEN_TESTER,
    SCREEN_OPTIONS,
    SCREEN_MUSIC
} BT360_SCREEN;

static VOID play_sfx(UI_SFX_ID id) {
    if (g_sfxEnabled) {
        UiSfx_Play(id);
    }
}

/* Language setting: 0 = automatic (console language), 1 = Español, 2 = English, 3 = Português */
static int g_langSetting = 0;

static VOID lang_apply(VOID) {
    int eff = g_langSetting;
    if (eff < 1 || eff > 3) {
        DWORD xl = XGetLanguage();
        /* XC_LANGUAGE_SPANISH = 5, XC_LANGUAGE_PORTUGUESE = 9; everything else falls back to English */
        eff = (xl == 5u) ? 1 : ((xl == 9u) ? 3 : 2);
    }
    g_lang = eff - 1;
}

/* Headset options (read by bt360.xex): auto-reconnect on/off and the headset tried first at power-on */
static BOOL g_audioAutoReconnect = TRUE;
static BYTE g_prefAudio[6];          /* all zero = automatic (last used) */

/* A title only sees its own game drive: map Hdd1: to the HDD partition so settings and screenshots can be saved. */
typedef struct _MGR_ANSI_STRING { USHORT Length; USHORT MaximumLength; PCHAR Buffer; } MGR_ANSI_STRING;
LONG __stdcall ObCreateSymbolicLink(MGR_ANSI_STRING* link, MGR_ANSI_STRING* device);

static VOID mount_drive(char* linkName, char* devName) {
    MGR_ANSI_STRING l, d;
    l.Buffer = linkName; l.Length = (USHORT)strlen(linkName); l.MaximumLength = (USHORT)(l.Length + 1u);
    d.Buffer = devName;  d.Length = (USHORT)strlen(devName);  d.MaximumLength = (USHORT)(d.Length + 1u);
    ObCreateSymbolicLink(&l, &d); /* already-mounted is fine */
}

static VOID mount_hdd1(VOID) {
    static char linkName[] = "\\??\\Hdd1:";
    static char devName[]  = "\\Device\\Harddisk0\\Partition1";
    static char usbLink[3][12] = { "\\??\\Usb0:", "\\??\\Usb1:", "\\??\\Usb2:" };
    static char usbDev[3][16]  = { "\\Device\\Mass0", "\\Device\\Mass1", "\\Device\\Mass2" };
    int i;
    mount_drive(linkName, devName);
    for (i = 0; i < 3; i++) mount_drive(usbLink[i], usbDev[i]); /* the installer also checks a USB launch.ini */
}

/* Copies Hdd1:\bt360.log to the first USB drive so users can attach it to a GitHub issue.
 * shortcut: only the first USB stick (Mass0), add Mass1/Mass2 if users report a second port not working. */
static BOOL copy_log_to_usb(VOID) {
    static char linkName[] = "\\??\\Usb0:";
    static char devName[]  = "\\Device\\Mass0";
    static BYTE buf[16384];
    FILE*  in;
    FILE*  out;
    size_t n;
    BOOL   ok = TRUE;

    static const char* const files[4] = { "Hdd1:\\launch.ini", "Usb0:\\launch.ini", "Hdd1:\\bt360.log",
                                          "Hdd1:\\blue360_update.log" }; /* DashLaunch prefers the USB one */
    int k;

    mount_drive(linkName, devName);
    out = fopen("Usb0:\\blue360_registro.txt", "wb");
    if (out == NULL) return FALSE;
    /* Diagnosis header: most "no log" reports are a plugin that never loaded, so say why */
    fprintf(out, "=== Blue360 v%s | plugin cargado: %s | Hdd1:\\bt360.xex: %s | app con plugin: %s\r\n",
            BLUE360_VERSION, g_ipc.loaded ? "SI" : "NO",
            (GetFileAttributesA("Hdd1:\\bt360.xex") != (DWORD)-1) ? "existe" : "NO existe",
            Inst_PluginBundled() ? "si" : "no");
    for (k = 0; k < 4; k++) {
        fprintf(out, "\r\n=== %s\r\n", files[k]);
        in = fopen(files[k], "rb");
        if (in == NULL) {
            fputs("(no existe)\r\n", out);
            continue;
        }
        /* only the newest 512 KB: older sessions make the copy slow and the report huge */
        if (fseek(in, 0, SEEK_END) == 0 && ftell(in) > 524288L) {
            fputs("(... solo los ultimos 512 KB ...)\r\n", out);
            fseek(in, -524288L, SEEK_END);
        } else {
            fseek(in, 0, SEEK_SET);
        }
        while ((n = fread(buf, 1, sizeof(buf), in)) > 0u) {
            if (fwrite(buf, 1, n, out) != n) { ok = FALSE; break; }
        }
        fclose(in);
    }
    if (fclose(out) != 0) ok = FALSE;
    return ok;
}

/* The copy runs on its own thread so the UI keeps drawing: 0 idle, 1 copying, 2 ok, 3 failed */
static volatile LONG g_logCopy = 0;

static DWORD WINAPI log_copy_thread(LPVOID unused) {
    (void)unused;
    InterlockedExchange(&g_logCopy, copy_log_to_usb() ? 2 : 3);
    return 0;
}

static VOID log_copy_start(VOID) {
    HANDLE h;
    if (InterlockedCompareExchange(&g_logCopy, 1, 0) != 0) return; /* already copying */
    h = CreateThread(NULL, 0, log_copy_thread, NULL, 0, NULL);
    if (h == NULL) InterlockedExchange(&g_logCopy, 3);
    else CloseHandle(h);
}

static VOID settings_load(VOID) {
    FILE* fp = fopen("Hdd1:\\bt360_theme.cfg", "rb");
    if (fp != NULL) {
        BYTE   cfg[10];
        size_t n;
        memset(cfg, 0, sizeof(cfg));
        n = fread(cfg, 1, sizeof(cfg), fp);
        fclose(fp);
        if (n >= 1u && cfg[0] <= 3u) g_langSetting = cfg[0];
        if (n >= 2u && cfg[1] <= 1u) g_sfxEnabled = (cfg[1] != 0u) ? TRUE : FALSE;
        /* Older 3-byte files: missing bytes stay zero = auto-reconnect on, automatic headset */
        g_audioAutoReconnect = (n >= 4u && cfg[3] == 1u) ? FALSE : TRUE;
        if (n >= 10u) memcpy(g_prefAudio, &cfg[4], 6u);
    }
}

/* Byte 0 = language setting, 1 = menu sounds, 2 = effective language, 3 = 1 if headset auto-reconnect is off,
 * 4..9 = preferred headset BD_ADDR (all zero = last used). Same layout parsed by src/bt360_lang.c. */
static VOID settings_save(VOID) {
    FILE* fp = fopen("Hdd1:\\bt360_theme.cfg", "wb");
    if (fp != NULL) {
        BYTE cfg[10];
        cfg[0] = (BYTE)g_langSetting;
        cfg[1] = (BYTE)(g_sfxEnabled ? 1 : 0);
        cfg[2] = (BYTE)(g_lang + 1);
        cfg[3] = (BYTE)(g_audioAutoReconnect ? 0 : 1);
        memcpy(&cfg[4], g_prefAudio, 6u);
        fwrite(cfg, 1, sizeof(cfg), fp);
        fclose(fp);
    }
}

static const WORD g_inputMasks[14] = {
    XINPUT_GAMEPAD_DPAD_UP,        XINPUT_GAMEPAD_DPAD_DOWN,
    XINPUT_GAMEPAD_DPAD_LEFT,      XINPUT_GAMEPAD_DPAD_RIGHT,
    XINPUT_GAMEPAD_START,          XINPUT_GAMEPAD_BACK,
    XINPUT_GAMEPAD_LEFT_THUMB,     XINPUT_GAMEPAD_RIGHT_THUMB,
    XINPUT_GAMEPAD_LEFT_SHOULDER,  XINPUT_GAMEPAD_RIGHT_SHOULDER,
    XINPUT_GAMEPAD_A,              XINPUT_GAMEPAD_B,
    XINPUT_GAMEPAD_X,              XINPUT_GAMEPAD_Y
};

#define REMAP_TOTAL_ROWS 23

/* Navigation & screen state */
static BT360_SCREEN           g_screen       = SCREEN_ROOT;
static float                  g_slideAnim    = 0.0f;
static float                  g_volAnim      = 80.0f;
static int                    g_rootSel      = 0;
static int                    g_btSel        = 0;
static int                    g_btScroll     = 0;
static int                    g_audioSel     = 0;
static int                    g_padSel       = 0;
static int                    g_remapPort    = 0;
static int                    g_inputPort    = 0; /* XInput user whose controller was used last (tester follows it) */
static XINPUT_GAMEPAD         g_portGp[4];        /* this frame's XInputGetState per user (native or ours) */
static BOOL                   g_portOn[4];
static int                    g_remapRow     = 0;
static int                    g_remapScroll  = 0;
static int                    g_remapPreset  = 0;
static BOOL                   g_remapWaitRelease = FALSE; /* mapping just changed: ignore input until all is released */
static int                    g_optSel       = 0;

static BOOL                   g_confirmExit   = FALSE;
static BOOL                   g_confirmForget = FALSE;
static BOOL                   g_capturing     = FALSE;
static BOOL                   g_wizardActive  = FALSE;
static int                    g_wizardStep    = 0;
static DWORD                  g_wizardReadyAt = 0;
static DWORD                  g_captureStart  = 0;
static XINPUT_GAMEPAD         g_captureBase;

#define WIZARD_STEPS 14
static const uint8_t g_wizardOrder[WIZARD_STEPS] = {
    BT360_IN_A, BT360_IN_B, BT360_IN_X, BT360_IN_Y,
    BT360_IN_LB, BT360_IN_RB, BT360_IN_LT, BT360_IN_RT,
    BT360_IN_BACK, BT360_IN_START,
    BT360_IN_DPAD_UP, BT360_IN_DPAD_DOWN, BT360_IN_DPAD_LEFT, BT360_IN_DPAD_RIGHT
};
static BT360_REMAP_PROFILE    g_editProf;
static BOOL                   g_editProfLoaded = FALSE;
static DWORD                  g_testerHoldBStart = 0;
static BOOL                   g_blockBAfterTester = FALSE;
static DWORD                  g_frameNum     = 0;

/* Input hold-repeat state */
static WORD                   g_prevLogicDir = 0u;
static WORD                   g_holdDir      = 0u;
static DWORD                  g_holdNextTick = 0u;

static BT360_IPC_STATUS       g_status;
static BT360_IPC_PORT_INFO    g_ports[4];
static BT360_IPC_DEVICE       g_btList[BT360_IPC_MAX_DEVICES * 2u];
static DWORD                  g_btListCount  = 0;
static BT360_IPC_AUDIO_STATUS g_audioStatus;
static XINPUT_GAMEPAD         g_liveRaw;
static XINPUT_GAMEPAD         g_liveMapped;
static BOOL                   g_liveValid    = FALSE;

static char                   g_toastMsg[128];
static DWORD                  g_toastUntil   = 0;

static VOID set_toast(const char* msg) {
    _snprintf_s(g_toastMsg, sizeof(g_toastMsg), _TRUNCATE, "%s", msg ? msg : "");
    g_toastUntil = GetTickCount() + 2600u;
}

static BOOL mgr_contains_ci(const char* hay, const char* needle) {
    size_t i, j;
    if (!hay || !needle || !*needle) return FALSE;
    for (i = 0; hay[i]; i++) {
        for (j = 0; needle[j]; j++) {
            char a = hay[i + j];
            char b = needle[j];
            if (!a) return FALSE;
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
        }
        if (!needle[j]) return TRUE;
    }
    return FALSE;
}

static UINT get_pad_icon(uint8_t padType, const char* name) {
    if (padType == 6u || mgr_contains_ci(name, "Xbox")) return UI_ICON_PAD_XBOX;
    if (padType == 2u || padType == 3u || padType == 5u ||
        mgr_contains_ci(name, "DualSense") || mgr_contains_ci(name, "DualShock") ||
        mgr_contains_ci(name, "PLAYSTATION") || mgr_contains_ci(name, "Wireless Controller")) {
        return UI_ICON_PAD_PS;
    }
    if (padType == 4u || mgr_contains_ci(name, "Switch") ||
        mgr_contains_ci(name, "Joy-Con") || mgr_contains_ci(name, "Pro Control") ||
        mgr_contains_ci(name, "Nintendo")) {
        return UI_ICON_PAD_NINTENDO;
    }
    return UI_ICON_GAMEPAD;
}

static UINT get_audio_icon(const char* name) {
    if (mgr_contains_ci(name, "Buds") || mgr_contains_ci(name, "Pods") ||
        mgr_contains_ci(name, "TWS")  || mgr_contains_ci(name, "Ear")) {
        return UI_ICON_EARBUDS;
    }
    return UI_ICON_HEADPHONES;
}

static const char* audio_state_str(uint8_t st) {
    switch (st) {
        case BT360_AUDIO_STATE_CONNECTING: return L(S_ST_CONNECTING);
        case BT360_AUDIO_STATE_CONNECTED:  return L(S_CONNECTED);
        case BT360_AUDIO_STATE_STREAMING:  return L(S_ST_STREAMING);
        default:                           return L(S_ST_IDLE);
    }
}

static const char* input_name(int idx) {
    return L(S_IN_0 + idx);
}

static const char* target_input_name(uint8_t idx) {
    if (idx == BT360_IN_NONE) return L(S_DISABLED);
    if (idx < BT360_REMAP_INPUT_COUNT) return input_name(idx);
    return L(S_ORIGINAL);
}

/* --- Connection feedback (manager-side only, no IPC changes) --- */
#define CONNECT_TIMEOUT_MS 15000u
#define RESULT_SHOW_MS     5000u
static BOOL  g_connActive   = FALSE;   /* a connection attempt is being tracked */
static BYTE  g_connAddr[6];
static DWORD g_connStart    = 0u;
static BOOL  g_connIsAudio  = FALSE;
static BOOL  g_connSawBusy  = FALSE;   /* audio went through CONNECTING / SWITCHING */
static BOOL  g_connByUser   = FALSE;   /* started from this Manager (background auto-reconnects fail silently) */
static BYTE  g_resAddr[6];
static BOOL  g_resOk        = FALSE;
static DWORD g_resUntil     = 0u;

static const BT360_IPC_DEVICE* find_dev(const BYTE addr[6]) {
    DWORD i;
    for (i = 0; i < g_btListCount; i++) {
        if (memcmp(g_btList[i].bdAddr, addr, 6u) == 0) return &g_btList[i];
    }
    return NULL;
}

static BOOL addr_is_zero(const BYTE addr[6]) {
    int i;
    for (i = 0; i < 6; i++) {
        if (addr[i] != 0u) return FALSE;
    }
    return TRUE;
}

static VOID conn_begin(const BYTE addr[6], BOOL isAudio, BOOL byUser) {
    memcpy(g_connAddr, addr, 6u);
    g_connActive  = TRUE;
    g_connStart   = GetTickCount();
    g_connIsAudio = isAudio;
    g_connSawBusy = FALSE;
    g_connByUser  = byUser;
    g_resUntil    = 0u;
}

static VOID conn_finish(BOOL ok) {
    const BT360_IPC_DEVICE* d = find_dev(g_connAddr);
    char buf[96];
    const char* name = (d != NULL && d->name[0]) ? d->name : NULL;
    if (name == NULL && g_connIsAudio && g_audioStatus.deviceName[0]) name = g_audioStatus.deviceName;
    if (name == NULL) name = L(S_DEVICE);

    memcpy(g_resAddr, g_connAddr, 6u);
    g_resOk      = ok;
    g_resUntil   = GetTickCount() + RESULT_SHOW_MS;
    g_connActive = FALSE;

    if (!ok && !g_connByUser) {
        g_resUntil = 0u; /* plugin retry that gave up: no toast, sound or "no response" row */
        return;
    }
    if (ok) {
        _snprintf_s(buf, sizeof(buf), _TRUNCATE, L(S_CONN_OK_FMT), name);
        set_toast(buf);
        play_sfx(SFX_CONFIRM);
    } else {
        set_toast(L(S_CONN_FAIL));
        play_sfx(SFX_ERROR);
    }
}

/* Called after every IPC poll: detects success/failure and plugin-initiated connections */
static VOID conn_update(VOID) {
    DWORD now = GetTickCount();
    BOOL audioBusy = (g_audioStatus.state == BT360_AUDIO_STATE_CONNECTING ||
                      (g_audioStatus.audioFlags & BT360_AFLAG_SWITCHING) != 0u);
    BOOL audioMatch = (memcmp(g_audioStatus.bdAddr, g_connAddr, 6u) == 0);

    if (!g_connActive) {
        /* Plugin-initiated (auto-reconnect / Guide switch): follow it on the matching row */
        if (audioBusy && !addr_is_zero(g_audioStatus.bdAddr) && now >= g_resUntil) {
            conn_begin(g_audioStatus.bdAddr, TRUE, FALSE);
            g_connSawBusy = TRUE;
        }
        return;
    }

    if (g_connIsAudio) {
        if (audioMatch && audioBusy) g_connSawBusy = TRUE;
        if (audioMatch && g_audioStatus.state >= BT360_AUDIO_STATE_CONNECTED &&
            (g_audioStatus.audioFlags & BT360_AFLAG_SWITCHING) == 0u) {
            conn_finish(TRUE);
            return;
        }
        if (g_connSawBusy && g_audioStatus.state == BT360_AUDIO_STATE_IDLE) {
            conn_finish(FALSE);
            return;
        }
    } else {
        const BT360_IPC_DEVICE* d = find_dev(g_connAddr);
        if (d != NULL && d->isConnected) {
            conn_finish(TRUE);
            return;
        }
    }
    if ((now - g_connStart) >= CONNECT_TIMEOUT_MS) conn_finish(FALSE);
}

/* Three pulsing dots used as an "in progress" indicator */
static VOID draw_busy_dots(float x, float y, DWORD rgb) {
    int i;
    for (i = 0; i < 3; i++) {
        DWORD ph = (g_frameNum + (DWORD)(i * 10)) % 30u;
        DWORD a = (ph < 15u) ? (0x50u + ph * 10u) : (0x50u + (30u - ph) * 10u);
        Ui_FillRect(x + (float)i * 11.0f, y, 7.0f, 7.0f, (a << 24) | (rgb & 0x00FFFFFFu));
    }
}

static BOOL resolve_ipc(VOID) {
    HANDLE hMod = NULL;
    memset(&g_ipc, 0, sizeof(g_ipc));

    if (!NT_OK(XexGetModuleHandle("bt360.xex", &hMod)) || hMod == NULL) {
        return FALSE;
    }

    XexGetProcedureAddress(hMod, BT360_ORD_GET_STATUS,          (PVOID*)&g_ipc.GetStatus);
    XexGetProcedureAddress(hMod, BT360_ORD_START_SCAN,          (PVOID*)&g_ipc.StartScan);
    XexGetProcedureAddress(hMod, BT360_ORD_STOP_SCAN,           (PVOID*)&g_ipc.StopScan);
    XexGetProcedureAddress(hMod, BT360_ORD_GET_DISCOVERED,      (PVOID*)&g_ipc.GetDiscovered);
    XexGetProcedureAddress(hMod, BT360_ORD_GET_PAIRED,          (PVOID*)&g_ipc.GetPaired);
    XexGetProcedureAddress(hMod, BT360_ORD_CONNECT_DEVICE,      (PVOID*)&g_ipc.ConnectDevice);
    XexGetProcedureAddress(hMod, BT360_ORD_DISCONNECT_DEVICE,   (PVOID*)&g_ipc.DisconnectDevice);
    XexGetProcedureAddress(hMod, BT360_ORD_FORGET_DEVICE,       (PVOID*)&g_ipc.ForgetDevice);
    XexGetProcedureAddress(hMod, BT360_ORD_GET_VOLUME,          (PVOID*)&g_ipc.GetVolume);
    XexGetProcedureAddress(hMod, BT360_ORD_SET_VOLUME,          (PVOID*)&g_ipc.SetVolume);
    XexGetProcedureAddress(hMod, BT360_ORD_GET_ACTIVE_PORTS,    (PVOID*)&g_ipc.GetActivePorts);
    XexGetProcedureAddress(hMod, BT360_ORD_TEST_RUMBLE,         (PVOID*)&g_ipc.TestRumble);
    XexGetProcedureAddress(hMod, BT360_ORD_GET_REMAP_PROFILE,   (PVOID*)&g_ipc.GetRemapProfile);
    XexGetProcedureAddress(hMod, BT360_ORD_SET_REMAP_PROFILE,   (PVOID*)&g_ipc.SetRemapProfile);
    XexGetProcedureAddress(hMod, BT360_ORD_RESET_REMAP_PROFILE, (PVOID*)&g_ipc.ResetRemapProfile);
    XexGetProcedureAddress(hMod, BT360_ORD_APPLY_REMAP_PRESET,  (PVOID*)&g_ipc.ApplyRemapPreset);
    XexGetProcedureAddress(hMod, BT360_ORD_SET_REMAP_BYPASS,    (PVOID*)&g_ipc.SetRemapBypass);
    XexGetProcedureAddress(hMod, BT360_ORD_GET_RAW_PORT_STATE,  (PVOID*)&g_ipc.GetRawPortState);
    XexGetProcedureAddress(hMod, BT360_ORD_GET_AUDIO_STATUS,    (PVOID*)&g_ipc.GetAudioStatus);
    XexGetProcedureAddress(hMod, BT360_ORD_CONNECT_AUDIO,       (PVOID*)&g_ipc.ConnectAudio);
    XexGetProcedureAddress(hMod, BT360_ORD_DISCONNECT_AUDIO,    (PVOID*)&g_ipc.DisconnectAudio);
    XexGetProcedureAddress(hMod, BT360_ORD_SET_MUTE,            (PVOID*)&g_ipc.SetMute);
    XexGetProcedureAddress(hMod, BT360_ORD_SET_AUDIO_CAPTURE,   (PVOID*)&g_ipc.SetAudioCapture);
    XexGetProcedureAddress(hMod, BT360_ORD_PLAY_TEST_TONE,      (PVOID*)&g_ipc.PlayTestTone);
    XexGetProcedureAddress(hMod, BT360_ORD_GET_USB_DIAG,        (PVOID*)&g_ipc.GetUsbDiag);
    XexGetProcedureAddress(hMod, BT360_ORD_GET_RAW_CAPTURE,     (PVOID*)&g_ipc.GetRawCapture);
    XexGetProcedureAddress(hMod, BT360_ORD_MUSIC_COMMAND,       (PVOID*)&g_ipc.MusicCommand);
    XexGetProcedureAddress(hMod, BT360_ORD_MUSIC_GET_STATUS,    (PVOID*)&g_ipc.MusicGetStatus);
    XexGetProcedureAddress(hMod, BT360_ORD_GET_VERSION,         (PVOID*)&g_ipc.GetVersion);

    g_ipc.loaded = (g_ipc.GetStatus != NULL) ? TRUE : FALSE;
    if (g_ipc.GetVersion == NULL || !g_ipc.GetVersion(g_pluginVer, sizeof(g_pluginVer))) {
        _snprintf_s(g_pluginVer, sizeof(g_pluginVer), _TRUNCATE, "<3.4.1");
    }
    /* DashLaunch can keep loading an old copy from another drive: the updater then offers this version again */
    Upd_SetPluginStale(g_ipc.loaded && strcmp(g_pluginVer, BLUE360_VERSION) != 0);
    return g_ipc.loaded;
}

static VOID reload_edit_profile(VOID) {
    uint8_t i;
    memset(&g_editProf, 0, sizeof(g_editProf));
    for (i = 0; i < BT360_REMAP_INPUT_COUNT; i++) g_editProf.btnMap[i] = i;
    g_editProfLoaded = FALSE;

    if (g_ipc.loaded && g_ipc.GetRemapProfile != NULL && g_ports[g_remapPort].active) {
        if (g_ipc.GetRemapProfile(g_ports[g_remapPort].deviceId, &g_editProf)) {
            g_editProf.isUsb = g_ports[g_remapPort].isUsb;
            memcpy(g_editProf.deviceId, g_ports[g_remapPort].deviceId, 6u);
            g_editProfLoaded = TRUE;
        }
    }
}

static VOID poll_ipc_data(VOID) {
    BT360_IPC_DEVICE disc[BT360_IPC_MAX_DEVICES];
    BT360_IPC_DEVICE paired[BT360_IPC_MAX_DEVICES];
    DWORD dCnt = 0, pCnt = 0, i, j;

    if (!g_ipc.loaded) {
        resolve_ipc();
        if (!g_ipc.loaded) return;
    }

    if (g_ipc.GetStatus)      g_ipc.GetStatus(&g_status);
    if (g_ipc.GetActivePorts) g_ipc.GetActivePorts(g_ports);
    if (g_ipc.GetAudioStatus) g_ipc.GetAudioStatus(&g_audioStatus);
    if (g_ipc.GetUsbDiag)     g_ipc.GetUsbDiag(&g_usbDiag);
    if (g_ipc.MusicGetStatus && g_screen == SCREEN_ROOT) g_ipc.MusicGetStatus(&g_music); /* the music screen asks every frame */

    g_btListCount = 0;
    if (g_ipc.GetPaired && g_ipc.GetPaired(paired, BT360_IPC_MAX_DEVICES, &pCnt)) {
        for (i = 0; i < pCnt && g_btListCount < (BT360_IPC_MAX_DEVICES * 2u); i++) {
            g_btList[g_btListCount++] = paired[i];
        }
    }
    if (g_ipc.GetDiscovered && g_ipc.GetDiscovered(disc, BT360_IPC_MAX_DEVICES, &dCnt)) {
        for (i = 0; i < dCnt && g_btListCount < (BT360_IPC_MAX_DEVICES * 2u); i++) {
            BOOL dup = FALSE;
            for (j = 0; j < g_btListCount; j++) {
                if (memcmp(g_btList[j].bdAddr, disc[i].bdAddr, 6u) == 0) {
                    if (disc[i].rssi != 0 && disc[i].rssi != -127) g_btList[j].rssi = disc[i].rssi;
                    if (disc[i].deviceClass == BT360_DEV_CLASS_AUDIO) g_btList[j].deviceClass = BT360_DEV_CLASS_AUDIO;
                    if (g_btList[j].name[0] == '\0' && disc[i].name[0] != '\0') {
                        memcpy(g_btList[j].name, disc[i].name, BT360_IPC_NAME_LEN);
                    }
                    if (disc[i].isConnected) g_btList[j].isConnected = 1u;
                    if (disc[i].reserved[0] != 0u && disc[i].reserved[0] != 0xFFu) {
                        g_btList[j].reserved[0] = disc[i].reserved[0];
                    }
                    dup = TRUE;
                    break;
                }
            }
            if (!dup) g_btList[g_btListCount++] = disc[i];
        }
    }

    if (g_btListCount == 0u) {
        g_btSel = 0;
        g_btScroll = 0;
    } else {
        if (g_btSel >= (int)g_btListCount) g_btSel = (int)g_btListCount - 1;
        if (g_btSel < 0) g_btSel = 0;
        if (g_btSel < g_btScroll) g_btScroll = g_btSel;
        if (g_btSel >= g_btScroll + DEV_VIS) g_btScroll = g_btSel - (DEV_VIS - 1);
    }

    if ((g_screen == SCREEN_REMAP || g_screen == SCREEN_TESTER) && !g_editProfLoaded && g_ports[g_remapPort].active) {
        reload_edit_profile();
    }
}

static int detect_pressed_input(const XINPUT_GAMEPAD* cur, const XINPUT_GAMEPAD* base) {
    int i;
    WORD newlyPressed = (WORD)(cur->wButtons & (~base->wButtons));
    if ((newlyPressed & BT360_XINPUT_GUIDE_BIT) != 0u) return BT360_IN_GUIDE;
    for (i = 0; i < 14; i++) {
        if ((newlyPressed & g_inputMasks[i]) != 0u) return i;
    }
    if (cur->bLeftTrigger >= 140u && base->bLeftTrigger < 100u)  return BT360_IN_LT;
    if (cur->bRightTrigger >= 140u && base->bRightTrigger < 100u) return BT360_IN_RT;
    return -1;
}

/* --- Authentic SystemScene.xur Reusable Primitives --- */
typedef enum _LEG_KIND { LEG_A = 0, LEG_B, LEG_X, LEG_Y, LEG_PILL } LEG_KIND;
typedef struct _LEGEND_ITEM {
    LEG_KIND    kind;
    const char* key;
    const char* label;
} LEGEND_ITEM;

static VOID draw_system_shell(const char* breadcrumb) {
    /* Authentic Xbox 360 3-band studio silver-grey horizon backdrop */
    Ui_FillGradRect(0.0f,   0.0f, UI_VIRTUAL_W, 220.0f, T->bgTop, 0xFF7E8388u);
    Ui_FillGradRect(0.0f, 220.0f, UI_VIRTUAL_W, 220.0f, 0xFF7E8388u, T->bgMid);
    Ui_FillGradRect(0.0f, 440.0f, UI_VIRTUAL_W, 280.0f, T->bgMid, T->bgBot);

    /* Clean Segoe UI Semilight 28px header (matches Console Settings / Storage Devices / Clock) */
    Ui_DrawText(UI_FONT_PIVOT, HEADER_X + 1.0f, 49.0f, 0x66000000u, breadcrumb);
    Ui_DrawText(UI_FONT_PIVOT, HEADER_X,        48.0f, T->headerText, breadcrumb);

    /* Subtle live status on far right of header */
    {
        float rx = PANEL_X + PANEL_W;
        char sbuf[80];
        sbuf[0] = '\0';
        if (g_connActive) {
            const BT360_IPC_DEVICE* d = find_dev(g_connAddr);
            const char* nm = (d != NULL && d->name[0]) ? d->name
                           : (g_audioStatus.deviceName[0] ? g_audioStatus.deviceName : L(S_DEVICE));
            if ((g_audioStatus.audioFlags & BT360_AFLAG_SWITCHING) != 0u) {
                _snprintf_s(sbuf, sizeof(sbuf), _TRUNCATE, "%s", L(S_HDR_SWITCHING));
            } else {
                _snprintf_s(sbuf, sizeof(sbuf), _TRUNCATE, L(S_HDR_CONNECTING), nm);
            }
        } else if (g_ipc.loaded && g_status.scanning) {
            _snprintf_s(sbuf, sizeof(sbuf), _TRUNCATE, L(S_HDR_SEARCHING), (unsigned)g_status.scanRemainingSec);
        }
        if (sbuf[0] != '\0') {
            float sw = Ui_MeasureText(UI_FONT_CAPTION, sbuf);
            draw_busy_dots(rx - sw - 44.0f, 64.0f, g_connActive ? XCOL_AMBER : 0xFFFFFFFFu);
            Ui_DrawTextRight(UI_FONT_CAPTION, rx + 1.0f, 59.0f, 0x55000000u, sbuf);
            Ui_DrawTextRight(UI_FONT_CAPTION, rx,        58.0f, T->headerText, sbuf);
        } else if (g_audioStatus.state >= BT360_AUDIO_STATE_CONNECTED) {
            char abuf[64];
            float aw;
            _snprintf_s(abuf, sizeof(abuf), _TRUNCATE, "%.20s  %u%%",
                        g_audioStatus.deviceName[0] ? g_audioStatus.deviceName : L(S_KIND_AUDIO),
                        g_audioStatus.muted ? 0u : (unsigned)g_audioStatus.volume);
            aw = Ui_MeasureText(UI_FONT_CAPTION, abuf) + 26.0f;
            Ui_DrawIcon(g_audioStatus.muted ? UI_ICON_MUTE : get_audio_icon(g_audioStatus.deviceName),
                        rx - aw, 57.0f, 18.0f, g_audioStatus.muted ? XCOL_RED : T->headerText);
            Ui_DrawTextRight(UI_FONT_CAPTION, rx + 1.0f, 59.0f, 0x55000000u, abuf);
            Ui_DrawTextRight(UI_FONT_CAPTION, rx,        58.0f, T->headerText, abuf);
        } else if (g_ipc.loaded && g_status.dongleReady) {
            Ui_DrawTextRight(UI_FONT_CAPTION, rx + 1.0f, 59.0f, 0x55000000u, L(S_HDR_BT_READY));
            Ui_DrawTextRight(UI_FONT_CAPTION, rx,        58.0f, T->headerSub, L(S_HDR_BT_READY));
        } else {
            Ui_DrawTextRight(UI_FONT_CAPTION, rx + 1.0f, 59.0f, 0x55000000u, L(S_HDR_NO_ADAPTER));
            Ui_DrawTextRight(UI_FONT_CAPTION, rx,        58.0f, XCOL_AMBER, L(S_HDR_NO_ADAPTER));
        }
    }
}

/* Draw the authentic 50/50 split Xbox 360 Settings container */
static VOID draw_split_container(float ox) {
    float px = PANEL_X + ox;
    /* Left column: pure white -> ivory */
    Ui_FillGradRect(px, PANEL_Y, LEFT_W, PANEL_H, T->leftTop, T->leftBot);
    /* Right column: matte slate grey */
    Ui_FillGradRect(px + LEFT_W, PANEL_Y, RIGHT_W, PANEL_H, T->rightTop, T->rightBot);
}

/* Draw the full-width Storage Devices container */
static VOID draw_full_container(float ox) {
    float px = PANEL_X + ox;
    Ui_FillGradRect(px, PANEL_Y, PANEL_W, PANEL_H, T->leftTop, T->leftBot);
}

/* Authentic Xbox 360 System Settings 1-line row (48px pitch, lush green gradient focus) */
static VOID draw_settings_row(float x, float y, float w, UINT iconId, const char* title, const char* rightVal, BOOL focused) {
    DWORD fg = focused ? T->focusText : T->rowText;
    DWORD sub = focused ? 0xE6FFFFFFu : T->rowSub;

    if (focused) {
        Ui_FillGradRect(x, y, w, ROW_H, T->focusTop, T->focusBot);
    } else {
        Ui_FillRect(x, y + ROW_H - 1.0f, w, 1.0f, T->ruleCol);
    }

    if (iconId < 32u) {
        Ui_DrawIcon(iconId, x + 16.0f, y + 10.0f, 26.0f, fg);
    }
    Ui_DrawText(UI_FONT_BODY, x + (iconId < 32u ? 54.0f : 22.0f), y + 12.0f, fg, title);
    if (rightVal != NULL && rightVal[0] != '\0') {
        Ui_DrawTextRight(UI_FONT_CAPTION, x + w - 18.0f, y + 15.0f, sub, rightVal);
    }
}

/* Authentic Xbox 360 Storage Devices 2-line rich row with official logo & mini fill bar */
static VOID draw_storage_row(float x, float y, float w, float h, UINT iconId,
                             const char* title, const char* sub, const char* rightTag,
                             int barPct, BOOL focused) {
    DWORD fg = focused ? T->focusText : T->rowText;
    DWORD sg = focused ? 0xEEFFFFFFu : T->rowSub;
    float iconY = y + (h - 44.0f) * 0.5f;
    float textX = x + 84.0f;

    if (focused) {
        Ui_FillGradRect(x, y, w, h, T->focusTop, T->focusBot);
    } else {
        Ui_FillRect(x, y + h - 1.0f, w, 1.0f, T->ruleCol);
    }

    if (iconId < 32u) {
        Ui_DrawIcon(iconId, x + 22.0f, iconY, 44.0f, fg);
    }

    Ui_DrawTextF(UI_FONT_TITLE, textX, y + 14.0f, fg, "%.38s", title ? title : "");

    /* Optional Xbox 360 Storage-style mini bar on Line 2 */
    if (barPct >= 0) {
        float bx = textX;
        float by = y + 54.0f;
        float bw = 72.0f;
        float bh = 10.0f;
        float fill = (bw * (float)(barPct > 100 ? 100 : barPct)) / 100.0f;
        Ui_FillRect(bx, by, bw, bh, focused ? 0x55000000u : 0xFFB8BFC4u);
        if (fill > 1.0f) {
            Ui_FillRect(bx, by, fill, bh, focused ? 0xFFFFFFFFu : 0xFF3E454Cu);
        }
        Ui_DrawText(UI_FONT_BODY, bx + bw + 14.0f, y + 48.0f, sg, sub ? sub : "");
    } else {
        Ui_DrawText(UI_FONT_BODY, textX, y + 48.0f, sg, sub ? sub : "");
    }

    if (rightTag != NULL && rightTag[0] != '\0') {
        Ui_DrawTextRight(UI_FONT_BODY, x + w - 26.0f, y + 48.0f, fg, rightTag);
    }
}

static VOID draw_legend(const LEGEND_ITEM* items, int count) {
    int i;
    float x = HEADER_X;
    DWORD now = GetTickCount();

    for (i = 0; i < count; i++) {
        float cy = LEGEND_Y + 14.0f;
        if (items[i].kind == LEG_PILL) {
            if (strcmp(items[i].key, "LB") == 0 || strcmp(items[i].key, "RB") == 0) {
                UINT sp = (items[i].key[0] == 'L') ? UI_SPRITE_LB : UI_SPRITE_RB;
                Ui_DrawColorSprite(sp, x, cy - 20.0f, 40.0f, 0xFFFFFFFFu);
                x += 46.0f;
            } else {
                float pw = Ui_MeasureText(UI_FONT_CAPTION, items[i].key) + 16.0f;
                if (pw < 34.0f) pw = 34.0f;
                Ui_DrawXboxPill(x, cy - 11.0f, pw, 22.0f, items[i].key, T->badgeBg, T->ruleCol, T->modalText);
                x += pw + 8.0f;
            }
        } else {
            DWORD col = XCOL_LIME;
            if (items[i].kind == LEG_B) col = XCOL_RED;
            else if (items[i].kind == LEG_X) col = XCOL_BLUE;
            else if (items[i].kind == LEG_Y) col = XCOL_AMBER;
            Ui_DrawXboxBtn(x, cy - 13.0f, 26.0f, items[i].key, col);
            x += 34.0f;
        }
        Ui_DrawText(UI_FONT_BODY, x + 1.0f, cy - 11.0f, 0x66000000u, items[i].label);
        Ui_DrawText(UI_FONT_BODY, x,        cy - 12.0f, T->headerText, items[i].label);
        x += Ui_MeasureText(UI_FONT_BODY, items[i].label) + 26.0f;
    }

    /* Right side subtle status toast; otherwise the creator signature, if the legend leaves room */
    if (now < g_toastUntil && g_toastMsg[0] != '\0') {
        float tw = Ui_MeasureText(UI_FONT_BODY, g_toastMsg) + 28.0f;
        float tx = PANEL_X + PANEL_W - tw;
        Ui_FillRect(tx, LEGEND_Y - 2.0f, tw, 32.0f, T->modalBg);
        Ui_DrawBorder(tx, LEGEND_Y - 2.0f, tw, 32.0f, 1.5f, XCOL_GREEN);
        Ui_DrawTextCenter(UI_FONT_BODY, tx + tw * 0.5f, LEGEND_Y + 2.0f, T->modalText, g_toastMsg);
    } else {
        char sig[64];
        _snprintf_s(sig, sizeof(sig), _TRUNCATE, "Blue360 v" BLUE360_VERSION "  •  %s", L(S_BYLINE));
        if (x + 24.0f < PANEL_X + PANEL_W - Ui_MeasureText(UI_FONT_CAPTION, sig)) {
            Ui_DrawTextRight(UI_FONT_CAPTION, PANEL_X + PANEL_W, LEGEND_Y + 7.0f,
                             (T->headerSub & 0x00FFFFFFu) | 0x99000000u, sig);
        }
    }
}

/* Something the user can report: a generic controller with no profile yet, or an adapter stuck starting */
static int generic_pad_port(VOID) {
    int i;
    for (i = 0; i < 4; i++) {
        if (g_ports[i].active && g_ports[i].padType == 1u) return i; /* BT_PAD_GENERIC_HID */
    }
    return -1;
}

/* Adapter attached but Bluetooth not up for 15 s (a normal start takes 1-3 s) */
static BOOL adapter_stuck(VOID) {
    static DWORD since = 0;
    DWORD now = GetTickCount();
    if (!(g_ipc.loaded && g_status.dongleReady && !g_status.btStackWorking)) {
        since = 0;
        return FALSE;
    }
    if (since == 0) since = now | 1u;
    return now - since > 15000u;
}

/* --- SCREEN 0: Configuración de Bluetooth (Menú Raíz estilo SystemScene.xur) --- */
#define ROOT_ROWS 8
static VOID draw_screen_root(VOID) {
    UINT icons[ROOT_ROWS];
    int i;
    int activePads = 0;
    float ox = g_slideAnim;
    float px = PANEL_X + ox;
    float rx = px + LEFT_W + 32.0f;
    BOOL  padIssue = (generic_pad_port() >= 0), adapterIssue = adapter_stuck();
    LEGEND_ITEM leg[2];

    for (i = 0; i < 4; i++) {
        if (g_ports[i].active) activePads++;
    }

    icons[0] = UI_ICON_BLUETOOTH;
    icons[1] = get_audio_icon(g_audioStatus.deviceName);
    icons[2] = UI_ICON_SPEAKER; /* shortcut: no note icon in the atlas yet, add one when it is re-baked */
    icons[3] = UI_ICON_PAD_XBOX;
    icons[4] = UI_ICON_SLIDERS;
    icons[5] = UI_ICON_GAMEPAD;
    icons[6] = UI_ICON_WARN;
    icons[7] = UI_ICON_SETTINGS;

    draw_system_shell(L(S_TITLE_ROOT));
    draw_split_container(ox);

    /* Left column: authentic Xbox 360 Settings rows flush from PANEL_Y */
    for (i = 0; i < ROOT_ROWS; i++) {
        char val[24];
        val[0] = '\0';
        if (i == 0 && g_btListCount > 0u) _snprintf_s(val, sizeof(val), _TRUNCATE, "%lu", (unsigned long)g_btListCount);
        else if (i == 1 && g_audioStatus.state >= BT360_AUDIO_STATE_CONNECTED) _snprintf_s(val, sizeof(val), _TRUNCATE, "%u%%", (unsigned)g_audioStatus.volume);
        else if (i == 2 && g_music.structSize >= sizeof(g_music) && g_music.state == BT360_MUSIC_STATE_PLAYING)
            _snprintf_s(val, sizeof(val), _TRUNCATE, "%s", L(S_PLAYING));
        else if (i == 3 && activePads > 0) _snprintf_s(val, sizeof(val), _TRUNCATE, "%d/4", activePads);
        else if (i == 6 && (padIssue || adapterIssue)) _snprintf_s(val, sizeof(val), _TRUNCATE, "!");

        draw_settings_row(px, PANEL_Y + (float)i * ROW_H, LEFT_W, icons[i], L(S_ROOT_LBL_0 + i), val, (i == g_rootSel));
    }

    /* Right column: current status + simple friendly description */
    Ui_DrawText(UI_FONT_TITLE, rx, PANEL_Y + 26.0f, T->rightText, L(S_ROOT_STATUS));
    Ui_DrawTextF(UI_FONT_BODY, rx + 10.0f, PANEL_Y + 62.0f, T->rightText,
                 L(S_ROOT_BT_FMT), (g_ipc.loaded && g_status.dongleReady) ? L(S_CONNECTED) : L(S_NO_ADAPTER_SHORT));
    Ui_DrawTextF(UI_FONT_BODY, rx + 10.0f, PANEL_Y + 88.0f, T->rightText,
                 L(S_ROOT_PADS_FMT), activePads);
    Ui_DrawTextF(UI_FONT_BODY, rx + 10.0f, PANEL_Y + 114.0f, T->rightText,
                 L(S_ROOT_AUDIO_FMT),
                 g_audioStatus.deviceName[0] ? g_audioStatus.deviceName : L(S_NONE));

    Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 178.0f, T->rightSub, L(S_ROOT_DESC_0 + g_rootSel));

    /* A detected problem replaces the volume tip with an invitation to report it */
    if (adapterIssue || padIssue) {
        Ui_DrawIcon(UI_ICON_WARN, rx, PANEL_Y + 426.0f, 22.0f, XCOL_AMBER);
        Ui_DrawText(UI_FONT_CAPTION, rx + 32.0f, PANEL_Y + 424.0f, XCOL_AMBER,
                    L(adapterIssue ? S_ROOT_HINT_ADAPTER : S_ROOT_HINT_PAD));
    } else {
        Ui_DrawText(UI_FONT_CAPTION, rx, PANEL_Y + 424.0f, T->rightSub, L(S_ROOT_TIP));
    }

    /* Exit Confirmation Modal (on B from root — authentic Xbox 360 dialog) */
    if (g_confirmExit) {
        float mw = 540.0f, mh = 196.0f;
        float mx = (UI_VIRTUAL_W - mw) * 0.5f;
        float my = (UI_VIRTUAL_H - mh) * 0.5f;
        Ui_FillRect(0.0f, 0.0f, UI_VIRTUAL_W, UI_VIRTUAL_H, 0xB8080A0Du);
        Ui_FillRect(mx, my, mw, mh, T->modalBg);
        Ui_DrawBorder(mx, my, mw, mh, 2.0f, XCOL_GREEN);
        Ui_DrawText(UI_FONT_TITLE, mx + 28.0f, my + 24.0f, T->modalText, L(S_EXIT_TITLE));
        Ui_DrawText(UI_FONT_BODY, mx + 28.0f, my + 66.0f, T->modalSub, L(S_EXIT_BODY));
        Ui_DrawXboxBtn(mx + 28.0f,  my + 136.0f, 26.0f, "A", XCOL_LIME);
        Ui_DrawText(UI_FONT_BODY, mx + 62.0f, my + 136.0f, T->modalText, L(S_EXIT_YES));
        Ui_DrawXboxBtn(mx + 200.0f, my + 136.0f, 26.0f, "B", XCOL_RED);
        Ui_DrawText(UI_FONT_BODY, mx + 234.0f, my + 136.0f, T->modalText, L(S_CANCEL));
    }

    leg[0].kind = LEG_A; leg[0].key = "A"; leg[0].label = L(S_SELECT);
    leg[1].kind = LEG_B; leg[1].key = "B"; leg[1].label = L(S_EXIT);
    draw_legend(leg, 2);
}

/* --- SCREEN 1: Dispositivos Bluetooth (Estilo Storage Devices — Lista rica 2 líneas) --- */
static VOID draw_screen_devices(VOID) {
    int i;
    float ox = g_slideAnim;
    float px = PANEL_X + ox;
    LEGEND_ITEM leg[4];

    draw_system_shell(L(S_ROOT_LBL_0));
    draw_full_container(ox);

    /* Top scan strip inside full-width Storage-style panel */
    Ui_FillRect(px, PANEL_Y, PANEL_W, 44.0f, g_status.scanning ? XCOL_GREEN : T->badgeBg);
    Ui_DrawIcon(UI_ICON_SEARCH, px + 20.0f, PANEL_Y + 10.0f, 24.0f, g_status.scanning ? 0xFFFFFFFFu : T->rowText);
    Ui_DrawText(UI_FONT_BODY, px + 54.0f, PANEL_Y + 10.0f, g_status.scanning ? 0xFFFFFFFFu : T->rowText,
                g_status.scanning ? L(S_SCAN_STRIP) : L(S_SCAN_PROMPT));
    if (g_status.scanning) {
        char cntBuf[48];
        unsigned rem = (unsigned)g_status.scanRemainingSec;
        unsigned long newCnt = 0;
        float prog;
        DWORD k;
        for (k = 0; k < g_btListCount; k++) {
            if (!g_btList[k].isPaired) newCnt++;
        }
        if (rem > 35u) rem = 35u;
        prog = (float)(35u - rem) / 35.0f;
        _snprintf_s(cntBuf, sizeof(cntBuf), _TRUNCATE, L(S_SCAN_LEFT_FMT), rem, newCnt);
        Ui_DrawTextRight(UI_FONT_BODY, px + PANEL_W - 24.0f, PANEL_Y + 10.0f, 0xFFFFFFFFu, cntBuf);
        draw_busy_dots(px + PANEL_W - 70.0f - Ui_MeasureText(UI_FONT_BODY, cntBuf), PANEL_Y + 19.0f, 0xFFFFFFFFu);
        /* Progress bar along the bottom edge of the strip */
        Ui_FillRect(px, PANEL_Y + 40.0f, PANEL_W, 4.0f, 0x55000000u);
        Ui_FillRect(px, PANEL_Y + 40.0f, PANEL_W * prog, 4.0f, XCOL_LIME);
    } else if (g_btListCount > 0u) {
        char cntBuf[32];
        _snprintf_s(cntBuf, sizeof(cntBuf), _TRUNCATE, L(S_DEV_COUNT_FMT), (unsigned long)g_btListCount);
        Ui_DrawTextRight(UI_FONT_CAPTION, px + PANEL_W - 24.0f, PANEL_Y + 14.0f, T->rowSub, cntBuf);
    }

    if (g_btListCount == 0u) {
        Ui_DrawIcon(UI_ICON_BLUETOOTH, px + PANEL_W * 0.5f - 24.0f, PANEL_Y + 172.0f, 48.0f, T->rowSub);
        Ui_DrawTextCenter(UI_FONT_TITLE, px + PANEL_W * 0.5f, PANEL_Y + 232.0f, T->rowText, L(S_EMPTY_TITLE));
        Ui_DrawTextCenter(UI_FONT_BODY, px + PANEL_W * 0.5f, PANEL_Y + 266.0f, T->rowSub, L(S_EMPTY_SUB));
    } else {
        DWORD now = GetTickCount();
        Ui_SetScissor(px, PANEL_Y + 44.0f, PANEL_W, PANEL_H - 44.0f);
        for (i = 0; i < DEV_VIS; i++) {
            int idx = g_btScroll + i;
            const BT360_IPC_DEVICE* d;
            float ry = PANEL_Y + 44.0f + (float)i * DEV_ROW_H;
            UINT ico;
            const char* tag;
            const char* kind;
            char sub[128];
            int barPct = -1;
            BOOL connecting, failed, justOk;
            if (idx >= (int)g_btListCount) break;
            d = &g_btList[idx];
            ico = (d->deviceClass == BT360_DEV_CLASS_AUDIO)
                ? get_audio_icon(d->name)
                : get_pad_icon(d->padType, d->name);
            kind = (d->deviceClass == BT360_DEV_CLASS_AUDIO) ? L(S_KIND_AUDIO) : L(S_KIND_PAD);
            connecting = (g_connActive && memcmp(d->bdAddr, g_connAddr, 6u) == 0);
            failed = (!connecting && !d->isConnected && !g_resOk && now < g_resUntil &&
                      memcmp(d->bdAddr, g_resAddr, 6u) == 0);
            justOk = (d->isConnected && g_resOk && now < g_resUntil && memcmp(d->bdAddr, g_resAddr, 6u) == 0);
            tag = d->isConnected ? L(S_TAG_CONNECTED) : (d->isPaired ? L(S_TAG_SAVED) : L(S_TAG_NEW));
            if (justOk) tag = "";

            if (connecting) {
                _snprintf_s(sub, sizeof(sub), _TRUNCATE, L(S_CONNECTING_FMT),
                            (unsigned long)((now - g_connStart) / 1000u));
                tag = "";
            } else if (failed) {
                _snprintf_s(sub, sizeof(sub), _TRUNCATE, "%s",
                            d->isPaired ? L(S_FAIL_HINT_SAVED) : L(S_FAIL_HINT_NEW));
                tag = "";
            } else if (d->isConnected && d->reserved[0] != 0u && d->reserved[0] != 0xFFu) {
                barPct = (int)d->reserved[0];
                _snprintf_s(sub, sizeof(sub), _TRUNCATE, L(S_BATT_FMT), (unsigned)d->reserved[0], kind);
            } else if (d->rssi != -127 && d->rssi != 0) {
                int sig = ((int)d->rssi + 100) * 2;
                if (sig < 5) sig = 5;
                if (sig > 100) sig = 100;
                barPct = sig;
                _snprintf_s(sub, sizeof(sub), _TRUNCATE, L(S_SIGNAL_FMT), kind,
                            sig >= 65 ? L(S_SIG_STRONG) : (sig >= 35 ? L(S_SIG_MED) : L(S_SIG_WEAK)));
            } else {
                _snprintf_s(sub, sizeof(sub), _TRUNCATE, "%s  •  %s", kind,
                            d->isConnected ? L(S_CONNECTED) : L(S_SAVED));
            }

            draw_storage_row(px, ry, PANEL_W, DEV_ROW_H, ico,
                             d->name[0] ? d->name : L(S_RESOLVING),
                             sub, tag, barPct, (idx == g_btSel));

            /* Live status pill on the right: connecting (animated) / no response / just connected */
            if (connecting || failed || justOk) {
                const char* pl = connecting ? L(S_TAG_CONNECTING) : (failed ? L(S_TAG_FAILED) : L(S_TAG_CONNECTED));
                DWORD pc = connecting ? XCOL_AMBER : (failed ? XCOL_RED : XCOL_GREEN);
                float pw = Ui_MeasureText(UI_FONT_CAPTION, pl) + 24.0f;
                float pxr = px + PANEL_W - 26.0f - pw;
                Ui_DrawXboxPill(pxr, ry + 46.0f, pw, 24.0f, pl, pc, 0xFFFFFFFFu, 0xFFFFFFFFu);
                if (connecting) {
                    draw_busy_dots(pxr - 40.0f, ry + 55.0f, (idx == g_btSel) ? 0xFFFFFFFFu : XCOL_AMBER);
                    /* thin indeterminate bar under the row */
                    {
                        float t = (float)((now - g_connStart) % 1200u) / 1200.0f;
                        Ui_FillRect(px, ry + DEV_ROW_H - 3.0f, PANEL_W, 3.0f, 0x33000000u);
                        Ui_FillRect(px + (PANEL_W - 160.0f) * t, ry + DEV_ROW_H - 3.0f, 160.0f, 3.0f, XCOL_AMBER);
                    }
                }
            }
        }
        Ui_ClearScissor();
    }

    /* Confirm Forget Modal */
    if (g_confirmForget && g_btListCount > 0u && g_btSel < (int)g_btListCount) {
        const BT360_IPC_DEVICE* d = &g_btList[g_btSel];
        float mw = 560.0f, mh = 204.0f;
        float mx = (UI_VIRTUAL_W - mw) * 0.5f;
        float my = (UI_VIRTUAL_H - mh) * 0.5f;
        Ui_FillRect(0.0f, 0.0f, UI_VIRTUAL_W, UI_VIRTUAL_H, 0xB8080A0Du);
        Ui_FillRect(mx, my, mw, mh, T->modalBg);
        Ui_DrawBorder(mx, my, mw, mh, 2.0f, XCOL_RED);
        Ui_DrawText(UI_FONT_TITLE, mx + 28.0f, my + 24.0f, T->modalText, L(S_FORGET_TITLE));
        Ui_DrawTextF(UI_FONT_BODY, mx + 28.0f, my + 62.0f, XCOL_GREEN, "%.30s", d->name[0] ? d->name : L(S_DEVICE));
        Ui_DrawText(UI_FONT_BODY, mx + 28.0f, my + 92.0f, T->modalSub, L(S_FORGET_BODY));
        Ui_DrawXboxBtn(mx + 28.0f,  my + 148.0f, 26.0f, "A", XCOL_LIME);
        Ui_DrawText(UI_FONT_BODY, mx + 62.0f, my + 148.0f, T->modalText, L(S_FORGET_YES));
        Ui_DrawXboxBtn(mx + 210.0f, my + 148.0f, 26.0f, "B", XCOL_RED);
        Ui_DrawText(UI_FONT_BODY, mx + 244.0f, my + 148.0f, T->modalText, L(S_CANCEL));
    }

    leg[0].kind = LEG_A; leg[0].key = "A";
    leg[0].label = (g_btListCount > 0u && g_btList[g_btSel].isConnected) ? L(S_DISCONNECT) : L(S_CONNECT);
    leg[1].kind = LEG_X; leg[1].key = "X"; leg[1].label = g_status.scanning ? L(S_STOP) : L(S_SEARCH);
    leg[2].kind = LEG_Y; leg[2].key = "Y"; leg[2].label = L(S_FORGET);
    leg[3].kind = LEG_B; leg[3].key = "B"; leg[3].label = L(S_BACK);
    draw_legend(leg, 4);
}

/* --- SCREEN 2: Audio inalámbrico --- */
/* --- Music folder browser: bt360.xex reads the folder from Hdd1:\bt360_music.cfg as plain text --- */
#define MUSIC_CFG_PATH    "Hdd1:\\bt360_music.cfg"
#define MUSIC_DEFAULT_DIR "Hdd1:\\Music"
#define DIR_MAX_ENTRIES   64
#define DIR_VISIBLE       7
static char g_musicFolder[MAX_PATH] = MUSIC_DEFAULT_DIR;
static BOOL g_dirOpen     = FALSE;
static BOOL g_dirSaved    = FALSE;
static char g_dirPath[MAX_PATH];
static char g_dirEntries[DIR_MAX_ENTRIES][80];
static int  g_dirCount    = 0;
static int  g_dirSel      = 0;
static int  g_dirScroll   = 0;
static int  g_dirMp3Count = 0;

static VOID music_folder_load(VOID) {
    FILE*  fp = fopen(MUSIC_CFG_PATH, "rb");
    size_t n  = 0;
    if (fp == NULL) return;
    n = fread(g_musicFolder, 1, sizeof(g_musicFolder) - 1u, fp);
    fclose(fp);
    g_musicFolder[n] = '\0';
    while (n > 0u && (g_musicFolder[n - 1u] == '\r' || g_musicFolder[n - 1u] == '\n' || g_musicFolder[n - 1u] == ' ')) {
        g_musicFolder[--n] = '\0';
    }
    if (n == 0u) strcpy_s(g_musicFolder, sizeof(g_musicFolder), MUSIC_DEFAULT_DIR);
}

static BOOL dir_ends_mp3(const char* name) {
    size_t n = strlen(name);
    if (n < 4u) return FALSE;
    return (_stricmp(name + n - 4u, ".mp3") == 0) ? TRUE : FALSE;
}

static BOOL dir_probe(const char* path) {
    char             pat[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE           hf;
    _snprintf_s(pat, sizeof(pat), _TRUNCATE, "%s\\*", path);
    hf = FindFirstFileA(pat, &fd);
    if (hf == INVALID_HANDLE_VALUE) return FALSE;
    FindClose(hf);
    return TRUE;
}

static VOID dir_scan(const char* path) {
    static const char* const drives[4] = { "Hdd1:", "Usb0:", "Usb1:", "Usb2:" };
    WIN32_FIND_DATAA fd;
    HANDLE           hf;
    char             pat[MAX_PATH];
    int              i, j;

    g_dirCount    = 0;
    g_dirSel      = 0;
    g_dirScroll   = 0;
    g_dirMp3Count = 0;
    strcpy_s(g_dirPath, sizeof(g_dirPath), path);

    if (g_dirPath[0] == '\0') {
        for (i = 0; i < 4 && g_dirCount < DIR_MAX_ENTRIES; i++) {
            if (dir_probe(drives[i])) {
                strcpy_s(g_dirEntries[g_dirCount++], sizeof(g_dirEntries[0]), drives[i]);
            }
        }
        return;
    }

    _snprintf_s(pat, sizeof(pat), _TRUNCATE, "%s\\*", g_dirPath);
    hf = FindFirstFileA(pat, &fd);
    if (hf == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == '.') continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (g_dirCount < DIR_MAX_ENTRIES) {
                strcpy_s(g_dirEntries[g_dirCount++], sizeof(g_dirEntries[0]), fd.cFileName);
            }
        } else if (dir_ends_mp3(fd.cFileName)) {
            g_dirMp3Count++;
        }
    } while (FindNextFileA(hf, &fd));
    FindClose(hf);

    for (i = 0; i < g_dirCount; i++) {
        for (j = i + 1; j < g_dirCount; j++) {
            if (_stricmp(g_dirEntries[i], g_dirEntries[j]) > 0) {
                char tmp[80];
                strcpy_s(tmp, sizeof(tmp), g_dirEntries[i]);
                strcpy_s(g_dirEntries[i], sizeof(g_dirEntries[0]), g_dirEntries[j]);
                strcpy_s(g_dirEntries[j], sizeof(g_dirEntries[0]), tmp);
            }
        }
    }
}

static VOID dir_save(const char* folder) {
    FILE*  fp;
    size_t n = strlen(folder);
    if (n == 0u) return;
    fp = fopen(MUSIC_CFG_PATH, "wb");
    if (fp == NULL) return;
    fwrite(folder, 1, n, fp);
    fclose(fp);
    strcpy_s(g_musicFolder, sizeof(g_musicFolder), folder);
    g_dirOpen  = FALSE;
    g_dirSaved = TRUE;
    set_toast(L(S_T_MUSIC_SAVED));
    if (g_ipc.MusicCommand != NULL) g_ipc.MusicCommand(BT360_MUSIC_PLAY);
}

static VOID music_folder_edit(VOID) {
    g_dirOpen  = TRUE;
    g_dirSaved = FALSE;
    if (g_musicFolder[0] != '\0' && dir_probe(g_musicFolder)) dir_scan(g_musicFolder);
    else dir_scan("");
}

static VOID dir_go_up(VOID) {
    char* slash;
    if (g_dirPath[0] == '\0') {
        g_dirOpen = FALSE;
        return;
    }
    slash = strrchr(g_dirPath, '\\');
    if (slash == NULL) {
        dir_scan("");
    } else {
        char parent[MAX_PATH];
        size_t len = (size_t)(slash - g_dirPath);
        if (len >= sizeof(parent)) len = sizeof(parent) - 1u;
        memcpy(parent, g_dirPath, len);
        parent[len] = '\0';
        dir_scan(parent);
    }
}

static VOID dir_handle_input(WORD pressed, WORD nav) {
    BOOL hasSelect = (g_dirPath[0] != '\0') ? TRUE : FALSE;
    int  total     = g_dirCount + (hasSelect ? 1 : 0);

    if (pressed & XINPUT_GAMEPAD_B) {
        play_sfx(SFX_BACK);
        dir_go_up();
        return;
    }
    if ((pressed & XINPUT_GAMEPAD_X) && hasSelect) {
        play_sfx(SFX_CONFIRM);
        dir_save(g_dirPath);
        return;
    }
    if (total > 0) {
        if (nav & XINPUT_GAMEPAD_DPAD_UP) {
            g_dirSel = (g_dirSel > 0) ? (g_dirSel - 1) : (total - 1);
            play_sfx(SFX_FOCUS);
        } else if (nav & XINPUT_GAMEPAD_DPAD_DOWN) {
            g_dirSel = (g_dirSel + 1 < total) ? (g_dirSel + 1) : 0;
            play_sfx(SFX_FOCUS);
        }
        if (g_dirSel < g_dirScroll) g_dirScroll = g_dirSel;
        if (g_dirSel >= g_dirScroll + DIR_VISIBLE) g_dirScroll = g_dirSel - DIR_VISIBLE + 1;
    }
    if ((pressed & XINPUT_GAMEPAD_A) && total > 0) {
        if (hasSelect && g_dirSel == 0) {
            play_sfx(SFX_CONFIRM);
            dir_save(g_dirPath);
        } else {
            int  idx = g_dirSel - (hasSelect ? 1 : 0);
            char next[MAX_PATH];
            if (idx >= 0 && idx < g_dirCount) {
                play_sfx(SFX_CONFIRM);
                if (g_dirPath[0] == '\0') strcpy_s(next, sizeof(next), g_dirEntries[idx]);
                else _snprintf_s(next, sizeof(next), _TRUNCATE, "%s\\%s", g_dirPath, g_dirEntries[idx]);
                dir_scan(next);
            }
        }
    }
}

static VOID draw_dir_browser(VOID) {
    float mx = 220.0f, my = 96.0f, mw = 840.0f, mh = 516.0f;
    float listY = my + 108.0f, rowH = 52.0f;
    BOOL  hasSelect = (g_dirPath[0] != '\0') ? TRUE : FALSE;
    int   total     = g_dirCount + (hasSelect ? 1 : 0);
    int   i;
    char  info[64];
    LEGEND_ITEM leg[3];

    Ui_FillRect(0.0f, 0.0f, UI_VIRTUAL_W, UI_VIRTUAL_H, 0xCC06090Eu);
    Ui_FillRect(mx, my, mw, mh, 0xFF141922u);
    Ui_FillRect(mx, my, mw, 3.0f, XCOL_LIME);
    Ui_DrawText(UI_FONT_TITLE, mx + 28.0f, my + 20.0f, 0xFFFFFFFFu, L(S_MUSIC_KB_TITLE));
    Ui_DrawText(UI_FONT_CAPTION, mx + 28.0f, my + 64.0f, 0xFFAEB7C4u,
                hasSelect ? g_dirPath : "Hdd1 / Usb");
    if (hasSelect) {
        _snprintf_s(info, sizeof(info), _TRUNCATE, "%d MP3", g_dirMp3Count);
        Ui_DrawTextRight(UI_FONT_CAPTION, mx + mw - 28.0f, my + 64.0f,
                         (g_dirMp3Count > 0) ? XCOL_LIME : 0xFF7B8594u, info);
    }
    Ui_FillRect(mx + 24.0f, my + 94.0f, mw - 48.0f, 1.0f, 0x33FFFFFFu);

    if (total == 0) {
        Ui_DrawTextCenter(UI_FONT_BODY, mx + mw * 0.5f, listY + 110.0f, 0xFFAEB7C4u, "--");
    } else {
        for (i = 0; i < DIR_VISIBLE && (g_dirScroll + i) < total; i++) {
            int   item = g_dirScroll + i;
            float ry   = listY + (float)i * rowH;
            BOOL  foc  = (item == g_dirSel) ? TRUE : FALSE;
            if (foc) Ui_FillGradRect(mx + 24.0f, ry, mw - 48.0f, rowH - 4.0f, T->focusTop, T->focusBot);
            else Ui_FillRect(mx + 24.0f, ry, mw - 48.0f, rowH - 4.0f, 0xFF1C2330u);

            if (hasSelect && item == 0) {
                _snprintf_s(info, sizeof(info), _TRUNCATE, "[ %s ]", L(S_FOLDER));
                Ui_DrawText(UI_FONT_BODY, mx + 44.0f, ry + 11.0f, foc ? 0xFFFFFFFFu : XCOL_LIME, info);
                _snprintf_s(info, sizeof(info), _TRUNCATE, "%d MP3", g_dirMp3Count);
                Ui_DrawTextRight(UI_FONT_CAPTION, mx + mw - 44.0f, ry + 15.0f,
                                 foc ? 0xFFFFFFFFu : 0xFFAEB7C4u, info);
            } else {
                int idx = item - (hasSelect ? 1 : 0);
                Ui_DrawText(UI_FONT_BODY, mx + 44.0f, ry + 11.0f, 0xFFFFFFFFu, g_dirEntries[idx]);
                Ui_DrawTextRight(UI_FONT_CAPTION, mx + mw - 44.0f, ry + 15.0f,
                                 foc ? 0xFFFFFFFFu : 0xFF7B8594u, ">");
            }
        }
    }

    leg[0].kind = LEG_A; leg[0].key = "A"; leg[0].label = L(S_SELECT);
    if (hasSelect) {
        leg[1].kind = LEG_X; leg[1].key = "X"; leg[1].label = L(S_FOLDER);
        leg[2].kind = LEG_B; leg[2].key = "B"; leg[2].label = L(S_BACK);
        draw_legend(leg, 3);
    } else {
        leg[1].kind = LEG_B; leg[1].key = "B"; leg[1].label = L(S_BACK);
        draw_legend(leg, 2);
    }
}

static VOID draw_screen_audio(VOID) {
    float ox = g_slideAnim;
    float px = PANEL_X + ox;
    float rx = px + LEFT_W + 32.0f;
    float rw = RIGHT_W - 64.0f;
    char vStr[16];
    LEGEND_ITEM leg[3];

    draw_system_shell(L(S_ROOT_LBL_1));
    draw_split_container(ox);

    _snprintf_s(vStr, sizeof(vStr), _TRUNCATE, "< %u%% >", (unsigned)g_audioStatus.volume);
    draw_settings_row(px, PANEL_Y + 0.0f * ROW_H, LEFT_W,
                      g_audioStatus.muted ? UI_ICON_MUTE : UI_ICON_SPEAKER,
                      L(S_VOLUME), vStr, (g_audioSel == 0));
    draw_settings_row(px, PANEL_Y + 1.0f * ROW_H, LEFT_W,
                      UI_ICON_MUTE, L(S_AUD_ROW_MUTE),
                      g_audioStatus.muted ? L(S_YES) : L(S_NO), (g_audioSel == 1));
    draw_settings_row(px, PANEL_Y + 2.0f * ROW_H, LEFT_W,
                      UI_ICON_SLIDERS, L(S_AUD_ROW_GAME),
                      g_audioStatus.captureEnabled ? L(S_ON) : L(S_OFF), (g_audioSel == 2));
    draw_settings_row(px, PANEL_Y + 3.0f * ROW_H, LEFT_W,
                      UI_ICON_SPEAKER, L(S_AUD_ROW_TEST),
                      g_audioStatus.testToneActive ? L(S_PLAYING) : L(S_PLAY), (g_audioSel == 3));
    draw_settings_row(px, PANEL_Y + 4.0f * ROW_H, LEFT_W,
                      get_audio_icon(g_audioStatus.deviceName), L(S_AUD_ROW_DISC),
                      "", (g_audioSel == 4));

    /* Right panel: Clean, simple Audio status (with live connection feedback) */
    Ui_DrawIcon(get_audio_icon(g_audioStatus.deviceName), rx, PANEL_Y + 28.0f, 52.0f, T->rightText);
    if (g_connActive && g_connIsAudio) {
        char cb[48];
        _snprintf_s(cb, sizeof(cb), _TRUNCATE, L(S_CONNECTING_FMT),
                    (unsigned long)((GetTickCount() - g_connStart) / 1000u));
        Ui_DrawText(UI_FONT_CAPTION, rx + 66.0f, PANEL_Y + 28.0f, XCOL_AMBER, cb);
        draw_busy_dots(rx + 72.0f + Ui_MeasureText(UI_FONT_CAPTION, cb), PANEL_Y + 33.0f, XCOL_AMBER);
    } else if (g_connIsAudio && !g_resOk && GetTickCount() < g_resUntil) {
        Ui_DrawText(UI_FONT_CAPTION, rx + 66.0f, PANEL_Y + 28.0f, XCOL_RED, L(S_CONN_FAIL));
    } else {
        Ui_DrawText(UI_FONT_CAPTION, rx + 66.0f, PANEL_Y + 28.0f,
                    (g_audioStatus.state >= BT360_AUDIO_STATE_CONNECTED) ? XCOL_LIME : T->rightSub,
                    audio_state_str(g_audioStatus.state));
    }
    Ui_DrawTextF(UI_FONT_TITLE, rx + 66.0f, PANEL_Y + 48.0f, T->rightText, "%.22s",
                 g_audioStatus.deviceName[0] ? g_audioStatus.deviceName : L(S_NO_HEADSET));
    Ui_FillRect(rx, PANEL_Y + 96.0f, rw, 1.0f, 0x44FFFFFFu);

    /* Volume bar */
    {
        float fillW = (rw * (g_audioStatus.muted ? 0.0f : g_volAnim)) / 100.0f;
        Ui_DrawTextF(UI_FONT_BODY, rx, PANEL_Y + 114.0f, T->rightText,
                     L(S_VOL_FMT), (unsigned)g_audioStatus.volume,
                     g_audioStatus.muted ? L(S_MUTED_PAREN) : "");
        Ui_FillRect(rx, PANEL_Y + 148.0f, rw, 14.0f, T->trackBg);
        if (fillW > 1.0f) {
            Ui_FillRect(rx, PANEL_Y + 148.0f, fillW, 14.0f, g_audioStatus.muted ? XCOL_RED : XCOL_LIME);
        }
    }

    Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 184.0f, T->rightSub, L(S_AUD_DESC_0 + g_audioSel));

    Ui_FillRect(rx, PANEL_Y + 278.0f, rw, 1.0f, 0x33FFFFFFu);
    Ui_DrawText(UI_FONT_TITLE, rx, PANEL_Y + 296.0f, T->rightText, L(S_SHORTCUTS_TITLE));
    Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 334.0f, T->rightSub, L(S_SHORTCUTS_BODY));

    leg[0].kind = LEG_A;    leg[0].key = "A";               leg[0].label = L(S_CHANGE);
    leg[1].kind = LEG_PILL; leg[1].key = L(S_LEFT_RIGHT);   leg[1].label = L(S_VOLUME);
    leg[2].kind = LEG_B;    leg[2].key = "B";               leg[2].label = L(S_BACK);
    draw_legend(leg, 3);
}

/* --- Music screen: design C of the prototypes canvas (dark, full screen) --- */
#define MUS_BG     0xFF16181Au
#define MUS_TEXT2  0xFFC8CCD0u
#define MUS_TEXT3  0xFFA9AEB3u
#define MUS_OFF    0xFF5E646Au
#define MUS_BTN    0xFF2A2D31u
#define MUS_TRACK  0xFF34383Cu

/* Filled triangle made of 1-px rows (the UI has no triangle primitive); right = points right */
static VOID draw_tri(float x, float y, float h, BOOL right, DWORD col) {
    float w = h * 0.86f, half = h * 0.5f;
    int   i;
    for (i = 0; i < (int)h; i++) {
        float t   = (float)i + 0.5f;
        float len = w * (1.0f - ((t > half) ? t - half : half - t) / half);
        Ui_FillRect(right ? x : x + w - len, y + (float)i, len, 1.0f, col);
    }
}

static VOID fmt_time(char* buf, size_t cap, DWORD ms) {
    DWORD s = ms / 1000u;
    _snprintf_s(buf, cap, _TRUNCATE, "%lu:%02lu", (unsigned long)(s / 60u), (unsigned long)(s % 60u));
}

static VOID draw_screen_music(VOID) {
    float cx = UI_VIRTUAL_W * 0.5f + g_slideAnim;
    float cy = 526.0f, bx = cx - 450.0f, bw = 900.0f;
    BOOL  have, playing, idle;
    char  buf[160], path[96], t1[16], t2[16];
    int   i;
    LEGEND_ITEM leg[7];

    if (g_ipc.MusicGetStatus != NULL) g_ipc.MusicGetStatus(&g_music);
    have    = (g_music.structSize >= sizeof(g_music)) ? TRUE : FALSE;
    playing = (have && g_music.state == BT360_MUSIC_STATE_PLAYING) ? TRUE : FALSE;
    idle    = (!have || g_music.state == BT360_MUSIC_STATE_STOPPED) ? TRUE : FALSE;

    Ui_FillRect(0.0f, 0.0f, UI_VIRTUAL_W, UI_VIRTUAL_H, MUS_BG);
    Ui_DrawText(UI_FONT_TITLE, HEADER_X + g_slideAnim, 44.0f, MUS_TEXT2, L(S_ROOT_LBL_2));

    /* Top right: folder (and the song's sub-folder) with the song number */
    if (!idle && g_music.artist[0] != '\0') {
        _snprintf_s(path, sizeof(path), _TRUNCATE, "%.50s\\%.40s", g_musicFolder, g_music.artist);
    } else {
        _snprintf_s(path, sizeof(path), _TRUNCATE, "%.60s", g_musicFolder);
    }
    if (!idle && g_music.index > 0u) {
        _snprintf_s(buf, sizeof(buf), _TRUNCATE, L(S_MUS_POS_FMT), path,
                    (unsigned long)g_music.index, (unsigned long)g_music.count);
    } else {
        _snprintf_s(buf, sizeof(buf), _TRUNCATE, "%s", path);
    }
    Ui_DrawTextRight(UI_FONT_CAPTION, UI_VIRTUAL_W - HEADER_X + g_slideAnim, 50.0f, MUS_TEXT3, buf);

    /* Song */
    if (idle) {
        Ui_DrawTextCenter(UI_FONT_PIVOT, cx, 134.0f, 0xFFFFFFFFu, L(S_MUS_IDLE));
        _snprintf_s(buf, sizeof(buf), _TRUNCATE, L(S_MUS_IDLE_HINT), g_musicFolder);
        Ui_DrawTextCenter(UI_FONT_BODY, cx, 194.0f, MUS_TEXT2, buf);
    } else {
        Ui_DrawTextCenter(UI_FONT_CAPTION, cx, 112.0f, playing ? XCOL_LIME : XCOL_AMBER, L(playing ? S_MUS_NOW : S_MUS_PAUSED));
        Ui_DrawTextCenter(Ui_MeasureText(UI_FONT_PIVOT, g_music.title) > bw + 160.0f ? UI_FONT_TITLE : UI_FONT_PIVOT,
                          cx, 134.0f, 0xFFFFFFFFu, g_music.title);
        Ui_DrawTextCenter(UI_FONT_TITLE, cx, 192.0f, MUS_TEXT2, g_music.artist);
    }

    /* Level history of what the headset hears, newest on the right */
    for (i = 0; i < (int)BT360_MUSIC_LEVELS; i++) {
        float h = have ? (float)g_music.levels[i] * 1.4f : 0.0f;
        if (h < 4.0f) h = 4.0f;
        Ui_FillRect(cx - 348.0f + (float)i * 22.0f, 400.0f - h, 14.0f, h, (h > 119.0f) ? XCOL_LIME : 0xD85DC21Eu);
    }

    /* Progress (the length is unknown until the plugin reads it: then only the time played shows) */
    Ui_FillRect(bx, 436.0f, bw, 4.0f, MUS_TRACK);
    if (have && g_music.durationMs > 0u) {
        float frac = (float)g_music.elapsedMs / (float)g_music.durationMs;
        Ui_FillRect(bx, 436.0f, bw * (frac > 1.0f ? 1.0f : frac), 4.0f, 0xFFFFFFFFu);
        fmt_time(t2, sizeof(t2), g_music.durationMs);
    } else {
        strcpy_s(t2, sizeof(t2), "--:--");
    }
    fmt_time(t1, sizeof(t1), (have && !idle) ? g_music.elapsedMs : 0u);
    Ui_DrawText(UI_FONT_CAPTION, bx, 448.0f, MUS_TEXT3, t1);
    Ui_DrawTextRight(UI_FONT_CAPTION, bx + bw, 448.0f, MUS_TEXT3, t2);

    /* Transport: previous, play/pause, next */
    Ui_DrawIcon(UI_ICON_BTN_BASE, cx - 112.0f, cy - 26.0f, 52.0f, MUS_BTN);
    Ui_FillRect(cx - 96.0f, cy - 9.0f, 3.0f, 18.0f, 0xFFFFFFFFu);
    draw_tri(cx - 92.0f, cy - 9.0f, 18.0f, FALSE, 0xFFFFFFFFu);
    Ui_DrawIcon(UI_ICON_BTN_BASE, cx - 32.0f, cy - 32.0f, 64.0f, 0xFFFFFFFFu);
    if (playing) {
        Ui_FillRect(cx - 9.0f, cy - 11.0f, 6.0f, 22.0f, MUS_BG);
        Ui_FillRect(cx + 3.0f, cy - 11.0f, 6.0f, 22.0f, MUS_BG);
    } else {
        draw_tri(cx - 8.0f, cy - 12.0f, 24.0f, TRUE, MUS_BG);
    }
    Ui_DrawIcon(UI_ICON_BTN_BASE, cx + 60.0f, cy - 26.0f, 52.0f, MUS_BTN);
    draw_tri(cx + 76.5f, cy - 9.0f, 18.0f, TRUE, 0xFFFFFFFFu);
    Ui_FillRect(cx + 93.0f, cy - 9.0f, 3.0f, 18.0f, 0xFFFFFFFFu);

    Ui_DrawTextRight(UI_FONT_CAPTION, cx - 134.0f, cy - 9.0f,
                     (have && g_music.shuffle) ? XCOL_LIME : MUS_OFF, L(S_MUS_SHUFFLE_ON));

    /* Volumes: music over game on the left, headset on the right */
    Ui_DrawIcon(UI_ICON_SPEAKER, bx, cy - 26.0f, 22.0f, MUS_TEXT2);
    Ui_DrawIcon(UI_ICON_GAMEPAD, bx, cy + 4.0f, 22.0f, MUS_TEXT2);
    if (have) {
        Ui_DrawTextF(UI_FONT_BODY, bx + 32.0f, cy - 26.0f, MUS_TEXT2, L(S_MUS_VOL_FMT), (unsigned long)g_music.musicVol);
        Ui_DrawTextF(UI_FONT_BODY, bx + 32.0f, cy + 4.0f, MUS_TEXT2, L(S_MUS_GAME_FMT), (unsigned long)g_music.gameVol);
    } else {
        Ui_DrawText(UI_FONT_BODY, bx + 32.0f, cy - 26.0f, MUS_TEXT2, "--");
        Ui_DrawText(UI_FONT_BODY, bx + 32.0f, cy + 4.0f, MUS_TEXT2, "--");
    }
    Ui_DrawTextCenter(UI_FONT_CAPTION, cx, cy + 56.0f, MUS_TEXT3, L(S_MUS_GUIDE_HINT));
    if (g_audioStatus.state >= BT360_AUDIO_STATE_CONNECTED) {
        _snprintf_s(buf, sizeof(buf), _TRUNCATE, L(S_MUS_HEADSET_FMT), g_audioStatus.muted ? 0u : (unsigned)g_audioStatus.volume);
    } else {
        _snprintf_s(buf, sizeof(buf), _TRUNCATE, "%s", L(S_MUS_NO_HEADSET));
    }
    Ui_DrawTextRight(UI_FONT_BODY, bx + bw - 32.0f, cy - 12.0f, MUS_TEXT2, buf);
    Ui_DrawIcon(get_audio_icon(g_audioStatus.deviceName), bx + bw - 24.0f, cy - 12.0f, 24.0f, MUS_TEXT2);

    if (g_dirOpen) {
        draw_dir_browser();
        return;
    }
    leg[0].kind = LEG_A;    leg[0].key = "A";             leg[0].label = L(playing ? S_PAUSE : S_PLAY);
    leg[1].kind = LEG_PILL; leg[1].key = "LB / RB";       leg[1].label = L(S_TRACK);
    leg[2].kind = LEG_PILL; leg[2].key = L(S_LEFT_RIGHT); leg[2].label = L(S_ROOT_LBL_2);
    leg[3].kind = LEG_PILL; leg[3].key = L(S_UP_DOWN);    leg[3].label = L(S_GAME);
    leg[4].kind = LEG_X;    leg[4].key = "X";             leg[4].label = L(S_FOLDER);
    leg[5].kind = LEG_Y;    leg[5].key = "Y";             leg[5].label = L(S_SHUFFLE);
    leg[6].kind = LEG_B;    leg[6].key = "B";             leg[6].label = L(S_BACK);
    draw_legend(leg, 7);
}

/* --- SCREEN 3: Mandos conectados (P1..P4 — Estilo Storage Devices) --- */
static VOID draw_screen_pads(VOID) {
    int i;
    float ox = g_slideAnim;
    float px = PANEL_X + ox;
    LEGEND_ITEM leg[4];

    draw_system_shell(L(S_ROOT_LBL_3));
    draw_full_container(ox);

    for (i = 0; i < 4; i++) {
        const BT360_IPC_PORT_INFO* p = &g_ports[i];
        char title[64];
        char sub[96];
        UINT ico = p->active ? get_pad_icon(p->padType, p->name) : UI_ICON_GAMEPAD;
        int barPct = -1;
        const char* btns = p->hasCustomRemap ? L(S_CUSTOM_BTNS) : L(S_NORMAL_BTNS);

        if (p->active) {
            _snprintf_s(title, sizeof(title), _TRUNCATE, L(S_PLAYER_NAME_FMT),
                        i + 1, p->name[0] ? p->name : L(S_WIRELESS_PAD));
            if (p->batteryInfo != 0u && p->batteryInfo != 0xFFu) {
                barPct = (int)p->batteryInfo;
                _snprintf_s(sub, sizeof(sub), _TRUNCATE, L(S_BATT_FMT), (unsigned)p->batteryInfo, btns);
            } else {
                _snprintf_s(sub, sizeof(sub), _TRUNCATE, "%s  •  %s",
                            p->isUsb ? L(S_WIRED) : L(S_WIRELESS), btns);
            }
        } else {
            _snprintf_s(title, sizeof(title), _TRUNCATE, L(S_PLAYER_FMT), i + 1);
            _snprintf_s(sub, sizeof(sub), _TRUNCATE, "%s", L(S_NO_PAD));
        }

        draw_storage_row(px, PANEL_Y + (float)i * 104.0f, PANEL_W, 104.0f, ico,
                         title, sub, p->active ? (p->isUsb ? L(S_TAG_CABLE) : "Bluetooth") : L(S_AVAILABLE),
                         barPct, (i == g_padSel));
    }

    if (g_ports[g_padSel].active && g_ports[g_padSel].padType == 1u) { /* generic: invite to send it */
        Ui_DrawIcon(UI_ICON_WARN, px + 24.0f, PANEL_Y + 440.0f, 22.0f, XCOL_AMBER);
        Ui_DrawText(UI_FONT_CAPTION, px + 56.0f, PANEL_Y + 438.0f, XCOL_AMBER, L(S_PADS_GENERIC));
    } else {
        Ui_DrawText(UI_FONT_CAPTION, px + 24.0f, PANEL_Y + 438.0f, T->rowSub, L(S_PADS_HINT));
    }

    leg[0].kind = LEG_A; leg[0].key = "A"; leg[0].label = L(S_TEST_RUMBLE);
    leg[1].kind = LEG_X; leg[1].key = "X"; leg[1].label = L(S_TEST_BUTTONS);
    leg[2].kind = LEG_Y; leg[2].key = "Y"; leg[2].label = L(S_SNAP_SHORT);
    leg[3].kind = LEG_B; leg[3].key = "B"; leg[3].label = L(S_BACK);
    draw_legend(leg, 4);
}

/* --- SCREEN 4: Asignación de botones --- */
static VOID draw_screen_remap(VOID) {
    int i;
    int visRows = 9;
    float ox = g_slideAnim;
    float px = PANEL_X + ox;
    float rx = px + LEFT_W + 32.0f;
    float rw = RIGHT_W - 64.0f;
    const BT360_IPC_PORT_INFO* p = &g_ports[g_remapPort];
    LEGEND_ITEM leg[5];

    draw_system_shell(L(S_ROOT_LBL_4));
    draw_split_container(ox);

    /* Port strip inside top of left column */
    Ui_FillRect(px, PANEL_Y, LEFT_W, 42.0f, T->badgeBg);
    Ui_DrawText(UI_FONT_CAPTION, px + 14.0f, PANEL_Y + 12.0f, T->rowText, L(S_PORT_LTRT));
    for (i = 0; i < 4; i++) {
        BOOL sel = (i == g_remapPort);
        Ui_DrawXboxPill(px + 138.0f + (float)i * 64.0f, PANEL_Y + 9.0f, 54.0f, 24.0f,
                        i == 0 ? "1" : (i == 1 ? "2" : (i == 2 ? "3" : "4")),
                        sel ? XCOL_GREEN : T->leftBot,
                        sel ? XCOL_LIME : T->ruleCol,
                        sel ? 0xFFFFFFFFu : T->rowText);
    }

    Ui_SetScissor(px, PANEL_Y + 42.0f, LEFT_W, PANEL_H - 42.0f);
    for (i = 0; i < visRows; i++) {
        int row = g_remapScroll + i;
        float ry = PANEL_Y + 42.0f + (float)i * ROW_H;
        char val[48];
        if (row >= REMAP_TOTAL_ROWS) break;

        if (row < (int)BT360_REMAP_INPUT_COUNT) {
            _snprintf_s(val, sizeof(val), _TRUNCATE, "↔ %s", target_input_name(g_editProf.btnMap[row]));
            draw_settings_row(px, ry, LEFT_W, 99u, input_name(row), val, (row == g_remapRow));
        } else if (row == 17) {
            _snprintf_s(val, sizeof(val), _TRUNCATE, "< %u%% >", (unsigned)g_editProf.deadzonePct);
            draw_settings_row(px, ry, LEFT_W, 99u, L(S_DEADZONE), val, (row == g_remapRow));
        } else {
            uint8_t bit = (uint8_t)(1u << (row - 18));
            BOOL on = ((g_editProf.flags & bit) != 0u);
            draw_settings_row(px, ry, LEFT_W, 99u, L(S_FLAG_0 + (row - 18)), on ? L(S_YES) : L(S_NO), (row == g_remapRow));
        }
    }
    Ui_ClearScissor();

    /* Right column: clean info & preset summary (NO live inputs clashing!) */
    Ui_DrawIcon(p->active ? get_pad_icon(p->padType, p->name) : UI_ICON_GAMEPAD, rx, PANEL_Y + 28.0f, 48.0f, T->rightText);
    Ui_DrawTextF(UI_FONT_TITLE, rx + 62.0f, PANEL_Y + 28.0f, T->rightText, L(S_PLAYER_FMT), g_remapPort + 1);
    Ui_DrawTextF(UI_FONT_BODY, rx + 62.0f, PANEL_Y + 56.0f, T->rightSub, "%.24s",
                 p->active ? (p->name[0] ? p->name : L(S_KIND_PAD)) : L(S_NO_PAD_PORT));
    Ui_FillRect(rx, PANEL_Y + 96.0f, rw, 1.0f, 0x44FFFFFFu);

    Ui_DrawText(UI_FONT_CAPTION, rx, PANEL_Y + 114.0f, T->rightText, L(S_QUICK_CFG));
    Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 138.0f, T->rightSub, L(S_PRESET_0 + g_remapPreset));

    Ui_FillRect(rx, PANEL_Y + 186.0f, rw, 1.0f, 0x33FFFFFFu);
    Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 200.0f, T->rightText, L(S_GENERIC_Q));
    Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 228.0f, T->rightSub, L(S_WIZARD_DESC));

    Ui_DrawText(UI_FONT_CAPTION, rx, PANEL_Y + 306.0f, T->rightSub, L(S_REMAP_HELP));

    if (g_wizardActive) {
        float mw = 600.0f, mh = 248.0f;
        float mx = (UI_VIRTUAL_W - mw) * 0.5f;
        float my = (UI_VIRTUAL_H - mh) * 0.5f;
        float prog = (float)(g_wizardStep + 1) / (float)WIZARD_STEPS;
        uint8_t targetIdx = g_wizardOrder[g_wizardStep];
        Ui_FillRect(0.0f, 0.0f, UI_VIRTUAL_W, UI_VIRTUAL_H, 0xB8080A0Du);
        Ui_FillRect(mx, my, mw, mh, T->modalBg);
        Ui_DrawBorder(mx, my, mw, mh, 2.0f, XCOL_GREEN);
        Ui_DrawTextF(UI_FONT_TITLE, mx + 28.0f, my + 22.0f, T->modalText,
                     L(S_WIZ_TITLE_FMT), g_wizardStep + 1, WIZARD_STEPS);
        Ui_FillRect(mx + 28.0f, my + 60.0f, mw - 56.0f, 10.0f, T->badgeBg);
        Ui_FillRect(mx + 28.0f, my + 60.0f, (mw - 56.0f) * prog, 10.0f, XCOL_GREEN);
        Ui_DrawText(UI_FONT_BODY, mx + 28.0f, my + 86.0f, T->modalSub, L(S_WIZ_PROMPT));
        Ui_DrawTextCenter(UI_FONT_PIVOT, mx + mw * 0.5f, my + 124.0f, XCOL_GREEN, input_name(targetIdx));
        {
            char portBuf[64];
            _snprintf_s(portBuf, sizeof(portBuf), _TRUNCATE, L(S_WIZ_LISTEN_FMT), g_remapPort + 1);
            Ui_DrawTextCenter(UI_FONT_CAPTION, mx + mw * 0.5f, my + 180.0f, T->modalSub, portBuf);
        }
        Ui_DrawTextCenter(UI_FONT_CAPTION, mx + mw * 0.5f, my + 208.0f, T->modalText, L(S_WIZ_KEYS));
    } else if (g_capturing) {
        float mw = 560.0f, mh = 180.0f;
        float mx = (UI_VIRTUAL_W - mw) * 0.5f;
        float my = (UI_VIRTUAL_H - mh) * 0.5f;
        Ui_FillRect(0.0f, 0.0f, UI_VIRTUAL_W, UI_VIRTUAL_H, 0xB8080A0Du);
        Ui_FillRect(mx, my, mw, mh, T->modalBg);
        Ui_DrawBorder(mx, my, mw, mh, 2.0f, XCOL_GREEN);
        Ui_DrawTextCenter(UI_FONT_TITLE, mx + mw * 0.5f, my + 42.0f, T->modalText, L(S_CAPTURE_TITLE));
        Ui_DrawTextF(UI_FONT_BODY, mx + 36.0f, my + 92.0f, T->modalSub,
                     L(S_CAPTURE_FMT), g_remapPort + 1, input_name(g_remapRow));
    }

    leg[0].kind = LEG_PILL; leg[0].key = "LB";    leg[0].label = L(S_ASSISTANT);
    leg[1].kind = LEG_A;    leg[1].key = "A";     leg[1].label = L(S_CHANGE);
    leg[2].kind = LEG_PILL; leg[2].key = "START"; leg[2].label = L(S_SAVE);
    leg[3].kind = LEG_Y;    leg[3].key = "Y";     leg[3].label = L(S_DEFAULT);
    leg[4].kind = LEG_B;    leg[4].key = "B";     leg[4].label = L(S_BACK);
    draw_legend(leg, 5);
}

/* --- SCREEN 5: Controller test (isolated: hold B for 1.5 s to leave) --- */
static VOID draw_pad_stick(float cx, float cy, float r, SHORT sx, SHORT sy, BOOL pressed, uint8_t dzPct) {
    float nx = (float)sx / 32768.0f;
    float ny = -(float)sy / 32768.0f;
    float dotR = r * 0.45f;
    float dx = cx + nx * (r - dotR);
    float dy = cy + ny * (r - dotR);
    float dz = (float)dzPct / 100.0f;
    float dzR = r * dz;
    BOOL moved = ((nx * nx + ny * ny) > (dz * dz + 0.0025f)) ? TRUE : FALSE;

    /* The drawing already shows the stick: only a translucent glow when it is clicked */
    if (pressed) {
        Ui_DrawIcon(UI_ICON_BTN_BASE, cx - r, cy - r, r * 2.0f, 0x8860C030u);
    }
    if (dzR > 3.0f) {
        Ui_DrawIcon(UI_ICON_BTN_RIM, cx - dzR, cy - dzR, dzR * 2.0f, XCOL_AMBER);
    }
    Ui_DrawIcon(UI_ICON_BTN_BASE, dx - dotR, dy - dotR, dotR * 2.0f,
                pressed ? 0xFFFFFFFFu : (moved ? XCOL_LIME : 0xFF8C949Au));
}

/* Pressed-button overlay on top of the controller drawing: translucent fill + solid rim */
static VOID draw_press_glow(float cx, float cy, float r, DWORD col) {
    Ui_DrawIcon(UI_ICON_BTN_BASE, cx - r, cy - r, r * 2.0f, (col & 0x00FFFFFFu) | 0x88000000u);
    Ui_DrawIcon(UI_ICON_BTN_RIM,  cx - r, cy - r, r * 2.0f, col);
}

typedef struct _TESTER_PAD_LAYOUT {
    float lxX, lxY;
    float rxX, rxY;
    float dpX, dpY;
    float backX, backY;
    float guideX, guideY;
    float startX, startY;
    float lbX, lbY;
    float rbX, rbY;
    float aX, aY;
    float bX, bY;
    float xX, xY;
    float yX, yY;
} TESTER_PAD_LAYOUT;

/* Calibrated button coordinates on the 5 normalized 360x240 Gamepad-Asset-Pack overlays */
static const TESTER_PAD_LAYOUT g_padLayouts[5] = {
    /* 0: Xbox 360 */
    {  73.0f, 124.0f,  230.0f, 180.0f,  128.0f, 176.0f, /* measured on a console capture of the 360 overlay */
      141.0f, 122.0f,  180.0f, 119.0f,  222.0f, 122.0f,
       84.0f,  52.0f,  276.0f,  52.0f,
      286.0f, 145.0f,  317.0f, 119.0f,  259.0f, 119.0f,  290.0f,  96.0f },
    /* 1: Xbox One S / Series X|S BLE */
    {  79.0f, 112.0f,  234.0f, 160.0f,  131.0f, 165.0f,
      150.0f, 121.0f,  180.0f,  80.0f,  210.0f, 121.0f,
       86.0f,  48.0f,  274.0f,  48.0f,
      282.0f, 143.0f,  308.0f, 119.0f,  257.0f, 119.0f,  282.0f,  96.0f },
    /* 2: DualShock 4 / DualShock 3 */
    { 123.0f, 151.0f,  237.0f, 151.0f,   75.0f, 118.0f,
      115.0f,  76.0f,  180.0f, 154.0f,  245.0f,  76.0f,
       82.0f,  54.0f,  278.0f,  54.0f,
      285.0f, 143.0f,  309.0f, 120.0f,  262.0f, 120.0f,  285.0f,  97.0f },
    /* 3: DualSense */
    { 123.0f, 153.0f,  237.0f, 153.0f,   70.0f, 118.0f,
      110.0f,  74.0f,  180.0f, 162.0f,  250.0f,  74.0f,
       74.0f,  46.0f,  286.0f,  46.0f,
      290.0f, 142.0f,  314.0f, 120.0f,  267.0f, 120.0f,  290.0f,  96.0f },
    /* 4: Nintendo Switch Pro */
    {  82.0f,  82.0f,  224.0f, 128.0f,  131.0f, 132.0f,
      146.0f,  51.0f,  204.0f,  78.0f,  214.0f,  51.0f,
       86.0f,  26.0f,  274.0f,  26.0f,
      275.0f, 105.0f,  300.0f,  83.0f,  251.0f,  83.0f,  275.0f,  62.0f }
};

static UINT get_pad_atlas_idx(uint8_t padType, const char* name) {
    /* Xbox first: "Xbox Wireless Controller" also contains the DualShock 4's "Wireless Controller" */
    if (padType == 6u || mgr_contains_ci(name, "Xbox Wireless") ||
        mgr_contains_ci(name, "Xbox Elite") || mgr_contains_ci(name, "Xbox One")) {
        return 1u;
    }
    if (padType == 3u || mgr_contains_ci(name, "DualSense")) return 3u;
    if (padType == 2u || padType == 5u || mgr_contains_ci(name, "DualShock") ||
        mgr_contains_ci(name, "PLAYSTATION") || mgr_contains_ci(name, "Wireless Controller")) {
        return 2u;
    }
    if (padType == 4u || mgr_contains_ci(name, "Switch") ||
        mgr_contains_ci(name, "Joy-Con") || mgr_contains_ci(name, "Pro Control") ||
        mgr_contains_ci(name, "Nintendo")) {
        return 4u;
    }
    return 0u;
}

static VOID draw_screen_tester(VOID) {
    float px = PANEL_X;
    DWORD now = GetTickCount();
    float exitProg = 0.0f;
    const BT360_IPC_PORT_INFO* p = &g_ports[g_remapPort];
    const XINPUT_GAMEPAD* g = &g_liveMapped;
    WORD b = g->wButtons;
    UINT padIdx = p->active ? get_pad_atlas_idx(p->padType, p->name) : 0u;
    const TESTER_PAD_LAYOUT* lay = &g_padLayouts[padIdx];
    /* Normalized controller overlays are 360x240; drawn at 0.90x (324x216), centered */
    const float k = 0.90f;
    float padW = (float)UI_COLOR_PAD_W * k;
    float padH = (float)UI_COLOR_PAD_H * k;
    float x0 = px + (PANEL_W - padW) * 0.5f;
    float y0 = PANEL_Y + 158.0f;
    float rx = px + PANEL_W - 24.0f;
    char hdr[80];
    LEGEND_ITEM leg[1];

#define PBX(v) (x0 + (float)(v) * k)
#define PBY(v) (y0 + (float)(v) * k)

    if (g_testerHoldBStart != 0u) {
        DWORD el = now - g_testerHoldBStart;
        exitProg = (el >= 1500u) ? 1.0f : ((float)el / 1500.0f);
    }

    draw_system_shell(L(S_ROOT_LBL_5));

    /* Full isolated panel */
    Ui_FillGradRect(px, PANEL_Y, PANEL_W, PANEL_H, T->rightTop, T->rightBot);
    Ui_DrawBorder(px, PANEL_Y, PANEL_W, PANEL_H, 1.5f, XCOL_GREEN);

    /* Header inside tester */
    if (p->active) {
        _snprintf_s(hdr, sizeof(hdr), _TRUNCATE, L(S_PLAYER_NAME_FMT), g_remapPort + 1,
                    p->name[0] ? p->name : L(S_ACTIVE_PAD));
    } else if (g_portOn[g_remapPort]) {
        _snprintf_s(hdr, sizeof(hdr), _TRUNCATE, L(S_PLAYER_NAME_FMT), g_remapPort + 1, "Xbox 360 Controller");
    } else {
        _snprintf_s(hdr, sizeof(hdr), _TRUNCATE, "%s", L(S_TESTER_ANY));
    }
    Ui_DrawIcon(p->active ? get_pad_icon(p->padType, p->name)
                          : (g_portOn[g_remapPort] ? UI_ICON_PAD_XBOX : UI_ICON_GAMEPAD),
                px + 24.0f, PANEL_Y + 18.0f, 38.0f, T->rightText);
    Ui_DrawText(UI_FONT_TITLE, px + 74.0f, PANEL_Y + 18.0f, T->rightText, hdr);
    Ui_DrawText(UI_FONT_CAPTION, px + 74.0f, PANEL_Y + 46.0f, T->rightSub, L(S_TESTER_HINT));
    if (p->active) {
        Ui_DrawBattery(px + PANEL_W - 110.0f, PANEL_Y + 26.0f, p->batteryInfo, T->rightSub, T->rightText);
    }
    Ui_FillRect(px + 20.0f, PANEL_Y + 72.0f, PANEL_W - 40.0f, 1.0f, 0x44FFFFFFu);

    /* Triggers: fill proportional to pressure, centered over each bumper */
    {
        float tw = 104.0f * k;
        float ty = PANEL_Y + 86.0f;
        float lx = PBX(lay->lbX) - tw * 0.5f;
        float rxt = PBX(lay->rbX) - tw * 0.5f;
        Ui_DrawText(UI_FONT_CAPTION, lx - 26.0f, ty, T->rightText, "LT");
        Ui_FillRect(lx, ty, tw, 16.0f, T->trackBg);
        if (g->bLeftTrigger > 2u) {
            Ui_FillRect(lx, ty, (tw * (float)g->bLeftTrigger) / 255.0f, 16.0f, XCOL_BLUE);
        }
        Ui_DrawBorder(lx, ty, tw, 16.0f, 1.0f, 0xFF3A3F44u);

        Ui_DrawText(UI_FONT_CAPTION, rxt + tw + 8.0f, ty, T->rightText, "RT");
        Ui_FillRect(rxt, ty, tw, 16.0f, T->trackBg);
        if (g->bRightTrigger > 2u) {
            float fw = (tw * (float)g->bRightTrigger) / 255.0f;
            Ui_FillRect(rxt + tw - fw, ty, fw, 16.0f, XCOL_BLUE);
        }
        Ui_DrawBorder(rxt, ty, tw, 16.0f, 1.0f, 0xFF3A3F44u);
    }

    /* Sculpted 3D LB/RB bumper badges above the controller shoulders */
    Ui_DrawColorSprite(UI_SPRITE_LB, PBX(lay->lbX) - 26.0f, PANEL_Y + 106.0f, 52.0f,
                       (b & XINPUT_GAMEPAD_LEFT_SHOULDER) ? XCOL_LIME : 0xFFE8ECF2u);
    Ui_DrawColorSprite(UI_SPRITE_RB, PBX(lay->rbX) - 26.0f, PANEL_Y + 106.0f, 52.0f,
                       (b & XINPUT_GAMEPAD_RIGHT_SHOULDER) ? XCOL_LIME : 0xFFE8ECF2u);

    /* Controller overlay matching the connected controller family (MIT Gamepad-Asset-Pack) */
    Ui_DrawColorPadType(padIdx, x0, y0, padW, padH, 0xFFFFFFFFu);

    if (b & XINPUT_GAMEPAD_LEFT_SHOULDER)  draw_press_glow(PBX(lay->lbX), PBY(lay->lbY), 15.0f * k, XCOL_LIME);
    if (b & XINPUT_GAMEPAD_RIGHT_SHOULDER) draw_press_glow(PBX(lay->rbX), PBY(lay->rbY), 15.0f * k, XCOL_LIME);

    /* Sticks: deadzone ring + live analog dot over the controller sticks */
    {
        /* Native pads bypass our remap: use XInput's own deadzone (7849/32767 = 24%), or worn sticks look held */
        uint8_t dz = p->active ? g_editProf.deadzonePct : 24u;
        draw_pad_stick(PBX(lay->lxX), PBY(lay->lxY), 22.0f * k, g->sThumbLX, g->sThumbLY,
                       (b & XINPUT_GAMEPAD_LEFT_THUMB) != 0u, dz);
        draw_pad_stick(PBX(lay->rxX), PBY(lay->rxY), 22.0f * k, g->sThumbRX, g->sThumbRY,
                       (b & XINPUT_GAMEPAD_RIGHT_THUMB) != 0u, dz);
    }

    /* D-pad: directional glow highlights over the pad's drawn D-pad */
    if (b & XINPUT_GAMEPAD_DPAD_UP)    draw_press_glow(PBX(lay->dpX),          PBY(lay->dpY - 12.0f), 8.5f * k, XCOL_LIME);
    if (b & XINPUT_GAMEPAD_DPAD_DOWN)  draw_press_glow(PBX(lay->dpX),          PBY(lay->dpY + 12.0f), 8.5f * k, XCOL_LIME);
    if (b & XINPUT_GAMEPAD_DPAD_LEFT)  draw_press_glow(PBX(lay->dpX - 12.0f),  PBY(lay->dpY),         8.5f * k, XCOL_LIME);
    if (b & XINPUT_GAMEPAD_DPAD_RIGHT) draw_press_glow(PBX(lay->dpX + 12.0f),  PBY(lay->dpY),         8.5f * k, XCOL_LIME);

    /* Back, Guide, Start & Face buttons: glow directly over each controller's drawn buttons */
    if (b & XINPUT_GAMEPAD_BACK)     draw_press_glow(PBX(lay->backX),  PBY(lay->backY),  10.0f * k, XCOL_BLUE);
    if (b & XINPUT_GAMEPAD_START)    draw_press_glow(PBX(lay->startX), PBY(lay->startY), 10.0f * k, XCOL_BLUE);
    if (b & BT360_XINPUT_GUIDE_BIT)  draw_press_glow(PBX(lay->guideX), PBY(lay->guideY), 16.0f * k, XCOL_LIME);
    if (b & XINPUT_GAMEPAD_Y)        draw_press_glow(PBX(lay->yX),     PBY(lay->yY),     13.0f * k, XCOL_AMBER);
    if (b & XINPUT_GAMEPAD_X)        draw_press_glow(PBX(lay->xX),     PBY(lay->xY),     13.0f * k, XCOL_BLUE);
    if (b & XINPUT_GAMEPAD_B)        draw_press_glow(PBX(lay->bX),     PBY(lay->bY),     13.0f * k, XCOL_RED);
    if (b & XINPUT_GAMEPAD_A)        draw_press_glow(PBX(lay->aX),     PBY(lay->aY),     13.0f * k, XCOL_LIME);

    /* Small numeric readouts in the side columns */
    Ui_DrawTextF(UI_FONT_CAPTION, px + 24.0f, PANEL_Y + 160.0f, T->rightText, "LT  %3u", (unsigned)g->bLeftTrigger);
    Ui_DrawText(UI_FONT_CAPTION, px + 24.0f, PANEL_Y + 196.0f, T->rightText, L(S_LEFT_STICK));
    Ui_DrawTextF(UI_FONT_CAPTION, px + 24.0f, PANEL_Y + 216.0f, T->rightSub,
                 "X %6d   Y %6d", (int)g->sThumbLX, (int)g->sThumbLY);

    _snprintf_s(hdr, sizeof(hdr), _TRUNCATE, "RT  %3u", (unsigned)g->bRightTrigger);
    Ui_DrawTextRight(UI_FONT_CAPTION, rx, PANEL_Y + 160.0f, T->rightText, hdr);
    Ui_DrawTextRight(UI_FONT_CAPTION, rx, PANEL_Y + 196.0f, T->rightText, L(S_RIGHT_STICK));
    _snprintf_s(hdr, sizeof(hdr), _TRUNCATE, "X %6d   Y %6d", (int)g->sThumbRX, (int)g->sThumbRY);
    Ui_DrawTextRight(UI_FONT_CAPTION, rx, PANEL_Y + 216.0f, T->rightSub, hdr);

#undef PBX
#undef PBY

    /* Hold B 1.5 s exit progress bar */
    Ui_FillRect(px + 24.0f, PANEL_Y + 430.0f, PANEL_W - 48.0f, 34.0f, T->trackBg);
    if (exitProg > 0.01f) {
        Ui_FillRect(px + 24.0f, PANEL_Y + 430.0f, (PANEL_W - 48.0f) * exitProg, 34.0f, XCOL_GREEN);
    }
    Ui_DrawBorder(px + 24.0f, PANEL_Y + 430.0f, PANEL_W - 48.0f, 34.0f, 1.0f, T->ruleCol);
    Ui_DrawTextCenter(UI_FONT_BODY, px + PANEL_W * 0.5f, PANEL_Y + 435.0f, T->rightText, L(S_TESTER_EXIT));

    leg[0].kind = LEG_B; leg[0].key = "B"; leg[0].label = L(S_HOLD_BACK);
    draw_legend(leg, 1);
}

/* Paired headsets in g_btList order (paired entries come first); returns count */
static int pref_audio_candidates(const BT360_IPC_DEVICE* out[], int maxOut) {
    DWORD i;
    int   n = 0;
    for (i = 0; i < g_btListCount && n < maxOut; i++) {
        if (g_btList[i].isPaired && g_btList[i].deviceClass == BT360_DEV_CLASS_AUDIO) {
            out[n++] = &g_btList[i];
        }
    }
    return n;
}

static BOOL pref_audio_is_auto(VOID) {
    static const BYTE zero[6] = { 0, 0, 0, 0, 0, 0 };
    return (memcmp(g_prefAudio, zero, 6u) == 0) ? TRUE : FALSE;
}

/* Display name of the preferred headset (full name, or its address if it is no longer listed) */
static VOID pref_audio_label(char* buf, size_t bufLen) {
    const BT360_IPC_DEVICE* cand[BT360_IPC_MAX_DEVICES];
    int n = pref_audio_candidates(cand, (int)BT360_IPC_MAX_DEVICES);
    int i;
    if (pref_audio_is_auto()) {
        _snprintf_s(buf, bufLen, _TRUNCATE, "%s", L(S_PREF_AUTO));
        return;
    }
    for (i = 0; i < n; i++) {
        if (memcmp(cand[i]->bdAddr, g_prefAudio, 6u) == 0 && cand[i]->name[0] != '\0') {
            _snprintf_s(buf, bufLen, _TRUNCATE, "%s", cand[i]->name);
            return;
        }
    }
    _snprintf_s(buf, bufLen, _TRUNCATE, "%02X:%02X:%02X:%02X:%02X:%02X",
                g_prefAudio[0], g_prefAudio[1], g_prefAudio[2], g_prefAudio[3], g_prefAudio[4], g_prefAudio[5]);
}

/* Step Automatic -> headset 1 -> ... -> headset N -> Automatic (dir = +1 / -1) */
static VOID pref_audio_cycle(int dir) {
    const BT360_IPC_DEVICE* cand[BT360_IPC_MAX_DEVICES];
    int n   = pref_audio_candidates(cand, (int)BT360_IPC_MAX_DEVICES);
    int cur = -1;
    int i;
    for (i = 0; i < n && !pref_audio_is_auto(); i++) {
        if (memcmp(cand[i]->bdAddr, g_prefAudio, 6u) == 0) cur = i;
    }
    cur = ((cur + 1 + dir + (n + 1)) % (n + 1)) - 1;
    if (cur < 0) memset(g_prefAudio, 0, 6u);
    else         memcpy(g_prefAudio, cand[cur]->bdAddr, 6u);
}

/* --- Aurora art: cover, background and icon for this title (42543336, manager/xex.xml) ---
 * Aurora keeps per-title art in <Aurora>\Data\GameData\42543336_<db id>\ and creates that folder when it
 * scans the app. We write a file that is missing or empty (Aurora's empty asset is 2048 bytes) or that holds
 * an older Blue360 art (FNV-1a in g_auroraOldArt), so art the user chose in Aurora is never replaced.
 * Aurora shows it the next time it starts. */
static const DWORD g_auroraOldArt[] = { /* every art version shipped before; add the current ones when art changes */
    0x5D523BE1u, 0x4FFECF8Du, 0xAEC3799Cu, 0xE5818A12u,
    0x45E75B4Au, 0x3324DAA7u, /* v3.2.0-v3.2.7 cover (GC) and background (BK) */
};

static DWORD fnv1a(DWORD h, const unsigned char* p, DWORD n) {
    while (n--) h = (h ^ *p++) * 0x01000193u;
    return h;
}

static BOOL aurora_is_old_art(const char* path) {
    static unsigned char buf[16384];
    DWORD  h = 0x811C9DC5u, got = 0, i;
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    while (ReadFile(f, buf, sizeof(buf), &got, NULL) && got > 0u) h = fnv1a(h, buf, got);
    CloseHandle(f);
    for (i = 0; i < sizeof(g_auroraOldArt) / sizeof(g_auroraOldArt[0]); i++) {
        if (h == g_auroraOldArt[i]) return TRUE;
    }
    return FALSE;
}

static BOOL aurora_write(const char* path, const unsigned char* data, DWORD len) {
    WIN32_FILE_ATTRIBUTE_DATA fa;
    HANDLE h;
    DWORD  done = 0;
    BOOL   ok;
    if (GetFileAttributesExA(path, GetFileExInfoStandard, &fa) && (fa.nFileSizeHigh != 0u || fa.nFileSizeLow > 2048u)
        && !aurora_is_old_art(path)) {
        return FALSE; /* already has current art, or art the user chose */
    }
    h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    ok = WriteFile(h, data, len, &done, NULL) && done == len;
    CloseHandle(h);
    if (!ok) DeleteFileA(path); /* a truncated asset would show garbage in Aurora */
    return ok;
}

static VOID aurora_art_install_in(const char* auroraDir) {
    char pattern[MAX_PATH], dir[MAX_PATH], path[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE f;
    _snprintf_s(pattern, sizeof(pattern), _TRUNCATE, "%s\\Data\\GameData\\42543336_*", auroraDir);
    f = FindFirstFileA(pattern, &fd);
    if (f == INVALID_HANDLE_VALUE) return;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0u) continue;
        _snprintf_s(dir, sizeof(dir), _TRUNCATE, "%s\\Data\\GameData\\%s", auroraDir, fd.cFileName);
        _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\GC42543336.asset", dir);
        aurora_write(path, g_auroraGC, (DWORD)sizeof(g_auroraGC));
        _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\BK42543336.asset", dir);
        aurora_write(path, g_auroraBK, (DWORD)sizeof(g_auroraBK));
        _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\GL42543336.asset", dir);
        aurora_write(path, g_auroraGL, (DWORD)sizeof(g_auroraGL));
    } while (FindNextFileA(f, &fd));
    FindClose(f);
}

/* Aurora's folder: the launch.ini "Default =" dashboard if it is an Aurora.xex on the HDD, else Hdd1:\Aurora */
static VOID aurora_art_install(VOID) {
    char  line[256], dir[MAX_PATH];
    FILE* fp = fopen("Hdd1:\\launch.ini", "rb");
    _snprintf_s(dir, sizeof(dir), _TRUNCATE, "Hdd1:\\Aurora");
    if (fp != NULL) {
        while (fgets(line, sizeof(line), fp) != NULL) {
            char* eq = strchr(line, '=');
            char* v;
            char* slash;
            if (_strnicmp(line, "Default", 7) != 0 || eq == NULL) continue;
            v = eq + 1;
            while (*v == ' ' || *v == '\t') v++;
            v[strcspn(v, "\r\n")] = '\0';
            slash = strrchr(v, '\\');
            if (slash == NULL || _stricmp(slash + 1, "Aurora.xex") != 0) break;
            *slash = '\0';
            if (_strnicmp(v, "Hdd:", 4) == 0)       _snprintf_s(dir, sizeof(dir), _TRUNCATE, "Hdd1:%s", v + 4);
            else if (_strnicmp(v, "Hdd1:", 5) == 0) _snprintf_s(dir, sizeof(dir), _TRUNCATE, "%s", v);
            break;
        }
        fclose(fp);
    }
    aurora_art_install_in(dir);
}

/* --- Diagnostic report sent over the internet (Options > Send report) --- */
#define REPORT_LOG_TAIL 40960L
#define REPORT_LOG_HEAD 8192L  /* start of the last session (adapter match, HCI init): the tail often misses it */
static char g_report[REPORT_LOG_TAIL + REPORT_LOG_HEAD + 2048];
static int  g_repUi = 0; /* 0 none, 1 asking consent, 2 sending/result */
static DWORD g_repSentTick = 0;

/* Appends src[0..n) to dst at *pos, hiding what could identify people nearby: the last three bytes of
 * every MAC (the first three only name the manufacturer) and every 'quoted' device name. */
static VOID report_append_redacted(const char* src, size_t n, char* dst, size_t* pos, size_t cap) {
    size_t i = 0, k;
    while (i < n && *pos + 1u < cap) {
        BOOL mac = (i + 17u <= n);
        for (k = 0; mac && k < 17u; k++) {
            mac = (k % 3u == 2u) ? (src[i + k] == ':') : (isxdigit((unsigned char)src[i + k]) != 0);
        }
        if (mac && (i == 0u || !isxdigit((unsigned char)src[i - 1u]))) {
            for (k = 0; k < 17u && *pos + 1u < cap; k++) {
                dst[(*pos)++] = (k >= 9u && k % 3u != 2u) ? 'x' : src[i + k];
            }
            i += 17u;
            continue;
        }
        if (src[i] == '\'') {
            size_t e = i + 1u;
            while (e < n && e - i < 80u && src[e] != '\'' && src[e] != '\n') e++;
            if (e < n && src[e] == '\'') {
                const char* tag = "'*'";
                while (*tag != '\0' && *pos + 1u < cap) dst[(*pos)++] = *tag++;
                i = e + 1u;
                continue;
            }
        }
        dst[(*pos)++] = src[i++];
    }
    dst[*pos] = '\0';
}

/* Same rule as the plugin's usb_rejected: wireless (E0) or vendor (FF) class and not an Xbox-protocol pad
 * (FF/5D, FF/47). A USB stick (If=08) or a keyboard is not an adapter. s = "VID=.. PID=.. Dev=../../.. If=../../.." */
static BOOL report_skip_is_adapter(const char* s) {
    const char* d = strstr(s, "Dev=");
    const char* i = strstr(s, "If=");
    if (i == NULL || strlen(i) < 8u) return FALSE;
    if (strncmp(i + 6, "5D", 2) == 0 || strncmp(i + 6, "47", 2) == 0) return FALSE;
    return strncmp(i + 3, "E0", 2) == 0 || strncmp(i + 3, "FF", 2) == 0 ||
           (d != NULL && (strncmp(d + 4, "E0", 2) == 0 || strncmp(d + 4, "FF", 2) == 0));
}

/* Builds g_report: a "key: value" header the server indexes, a blank line, the start of the last plugin
 * session (when the tail does not reach it), then the plugin log tail. */
static DWORD report_build(VOID) {
    static char tail[REPORT_LOG_TAIL + 1];
    static char head[REPORT_LOG_HEAD + 1];
    char dongle[128] = "no detectado";
    char inis[40] = "", lines[40] = "", plug[16] = "no";
    WIN32_FILE_ATTRIBUTE_DATA fa;
    char line[512];
    size_t pos = 0, n = 0, h = 0;
    long at = 0, session = -1, tailStart = 0;
    FILE* fp = fopen("Hdd1:\\bt360.log", "rb");

    if (fp != NULL) {
        /* last adapter line of the whole log: the USB lines are written once at boot, long before the tail */
        while (fgets(line, sizeof(line), fp) != NULL) {
            const char* m = strstr(line, "USB MATCH: Dongle BT ");
            const char* s = strstr(line, "USB SKIP: ");
            if (strstr(line, "System Plugin v") != NULL) session = at;
            if (m != NULL)      _snprintf_s(dongle, sizeof(dongle), _TRUNCATE, "%s", m + 21);
            else if (s != NULL && report_skip_is_adapter(s + 10))
                _snprintf_s(dongle, sizeof(dongle), _TRUNCATE, "no compatible %s", s + 10);
            dongle[strcspn(dongle, "\r\n")] = '\0';
            at = ftell(fp);
        }
        tailStart = (at > REPORT_LOG_TAIL) ? at - REPORT_LOG_TAIL : 0;
        if (session >= 0 && session < tailStart && fseek(fp, session, SEEK_SET) == 0) {
            h = fread(head, 1, (size_t)((tailStart - session < REPORT_LOG_HEAD) ? tailStart - session : REPORT_LOG_HEAD), fp);
        }
        if (fseek(fp, tailStart, SEEK_SET) == 0) n = fread(tail, 1, REPORT_LOG_TAIL, fp);
        fclose(fp);
    }
    head[h] = '\0';
    tail[n] = '\0';
    if (h == (size_t)REPORT_LOG_HEAD) { /* end the head on a whole line */
        char* nl = strrchr(head, '\n');
        if (nl != NULL) nl[1] = '\0';
    }
    if (strcmp(dongle, "no detectado") == 0 && g_ipc.loaded && g_status.dongleReady) {
        /* the boot lines can be missing from the log (ring full before the HDD mounted): ask the plugin */
        _snprintf_s(dongle, sizeof(dongle), _TRUNCATE, "VID=%04X PID=%04X REV=%04X (plugin)",
                    (unsigned)g_status.dongleVid, (unsigned)g_status.donglePid, (unsigned)g_status.dongleRev);
    }
    { /* which launch.ini files exist: DashLaunch uses the first (USB before HDD) */
        const char* p;
        int i;
        for (i = 0; (p = Inst_IniPath(i)) != NULL; i++) {
            if (GetFileAttributesA(p) != (DWORD)-1) {
                size_t l = strlen(inis);
                _snprintf_s(inis + l, sizeof(inis) - l, _TRUNCATE, " %.4s", p);
                if (Inst_IniHasPlugin(i)) {
                    l = strlen(lines);
                    _snprintf_s(lines + l, sizeof(lines) - l, _TRUNCATE, " %.4s", p);
                }
            }
        }
    }
    if (GetFileAttributesExA("Hdd1:\\bt360.xex", GetFileExInfoStandard, &fa)) {
        _snprintf_s(plug, sizeof(plug), _TRUNCATE, "%lu B", (unsigned long)fa.nFileSizeLow);
    }
    _snprintf_s(g_report, sizeof(g_report), _TRUNCATE,
                "Blue360 report\nversion: %s\ndongle: %s\nplugin: %s\nplugin_version: %s\nadapter_ready: %s\nstack_working: %s\n"
                "usb_rejected: %04X:%04X class %02X/%02X/%02X/%02X\nhci_manufacturer: %u\npaired: %lu\nlang: %d\n"
                "launch_ini:%s\nplugin_line:%s\nplugin_file: %s\nkernel: %u\n\n",
                BLUE360_VERSION, dongle, g_ipc.loaded ? "si" : "no", g_ipc.loaded ? g_pluginVer : "-",
                (g_ipc.loaded && g_status.dongleReady) ? "si" : "no",
                (g_ipc.loaded && g_status.btStackWorking) ? "si" : "no",
                (unsigned)g_usbDiag.skipVid, (unsigned)g_usbDiag.skipPid,
                (unsigned)g_usbDiag.skipClass[0], (unsigned)g_usbDiag.skipClass[1],
                (unsigned)g_usbDiag.skipClass[2], (unsigned)g_usbDiag.skipClass[3],
                (unsigned)g_usbDiag.hciManufacturer,
                (unsigned long)g_status.pairedCount, g_langSetting, inis[0] ? inis : " ninguno",
                lines[0] ? lines : " ninguno", plug, (unsigned)Inst_KernelBuild());
    pos = strlen(g_report);
    if (head[0] != '\0') {
        report_append_redacted(head, strlen(head), g_report, &pos, sizeof(g_report));
        report_append_redacted("[...]\n", 6u, g_report, &pos, sizeof(g_report));
    }
    {
        const char* start = tail;
        if (tailStart > 0) { /* cut in the middle of a line: start at the next one */
            const char* nl = strchr(tail, '\n');
            if (nl != NULL) start = nl + 1;
        }
        if (fp == NULL) start = "(Hdd1:\\bt360.log no existe)\n";
        report_append_redacted(start, strlen(start), g_report, &pos, sizeof(g_report));
    }
    return (DWORD)pos;
}

static VOID report_modal_input(const XINPUT_GAMEPAD* cur, const XINPUT_GAMEPAD* prev) {
    WORD pressed = (WORD)(cur->wButtons & (~prev->wButtons));
    if (g_repUi == 1) {
        if (pressed & XINPUT_GAMEPAD_A) {
            if (Upd_StartReport(g_report, report_build())) { g_repUi = 2; play_sfx(SFX_CONFIRM); }
            else play_sfx(SFX_ERROR); /* an update check is using the network: try again in a moment */
        } else if (pressed & XINPUT_GAMEPAD_B) {
            g_repUi = 0;
            play_sfx(SFX_BACK);
        }
    } else if (Upd_ReportState() != REP_SENDING && (pressed & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B))) {
        if (Upd_ReportState() == REP_SENT) g_repSentTick = GetTickCount() | 1u; /* keep its number for report_open */
        else Upd_ReportReset();
        g_repUi = 0;
        play_sfx(SFX_CONFIRM);
    }
}

/* Users pressed Send twice in a row (two copies of the same log): within 10 minutes show the number again */
static VOID report_open(VOID) {
    g_repUi = (Upd_ReportState() == REP_SENT && GetTickCount() - g_repSentTick < 600000u) ? 2 : 1;
}

/* --- "Send my controller" (Pads > Y): records which raw HID bytes each button changes and sends it as a
 * "kind: controller" report, so pads the generic parser misreads (GameSir, Ipega...) get a proper mapping --- */
#define PC_STEPS     21
#define PC_BASE_MS   2500u  /* "release everything": the last 1.5 s are sampled as the rest state */
#define PC_PRESS_MS  6000u  /* no change by then: the pad lacks that button */
#define PC_SETTLE_MS 150u
typedef enum { PC_NONE = 0, PC_INTRO, PC_BASE, PC_PRESS, PC_RELEASE, PC_CONFIRM } PC_PHASE;
static const uint8_t g_pcIn[17] = { BT360_IN_A, BT360_IN_B, BT360_IN_X, BT360_IN_Y, BT360_IN_LB, BT360_IN_RB,
    BT360_IN_LT, BT360_IN_RT, BT360_IN_BACK, BT360_IN_START, BT360_IN_LTHUMB, BT360_IN_RTHUMB, BT360_IN_DPAD_UP,
    BT360_IN_DPAD_DOWN, BT360_IN_DPAD_LEFT, BT360_IN_DPAD_RIGHT, BT360_IN_GUIDE };
static const char* const g_pcKey[PC_STEPS] = { "A", "B", "X", "Y", "LB", "RB", "LT", "RT", "BACK", "START", "LS",
    "RS", "UP", "DOWN", "LEFT", "RIGHT", "GUIDE", "LS_RIGHT", "LS_DOWN", "RS_RIGHT", "RS_DOWN" };
static PC_PHASE g_pc = PC_NONE;
static int      g_pcPort = 0, g_pcStep = 0, g_pcFound = 0;
static DWORD    g_pcTick = 0, g_pcHitTick = 0;
static BT360_IPC_RAW_CAPTURE g_pcCap;
static uint8_t  g_pcSeen[BT360_CAP_REPORTS];
static uint8_t  g_pcMin[BT360_CAP_REPORTS][BT360_CAP_REPORT_MAX];
static uint8_t  g_pcMax[BT360_CAP_REPORTS][BT360_CAP_REPORT_MAX];
static char     g_pcLine[PC_STEPS][200];

static const char* pc_label(int step) {
    return (step < 17) ? input_name(g_pcIn[step]) : L(S_SNAP_LS_X + (step - 17));
}

static VOID pc_start(int port) {
    memset(g_pcSeen, 0, sizeof(g_pcSeen));
    memset(g_pcMin, 0, sizeof(g_pcMin));
    memset(g_pcMax, 0, sizeof(g_pcMax));
    memset(g_pcLine, 0, sizeof(g_pcLine));
    g_pcPort = port;
    g_pcStep = 0;
    g_pcFound = 0;
    g_pcTick = GetTickCount();
    g_pc = PC_INTRO;
}

static BOOL pc_poll(VOID) {
    return g_ipc.GetRawCapture != NULL && g_ipc.GetRawCapture((DWORD)g_pcPort, &g_pcCap) &&
           g_pcCap.structSize >= sizeof(g_pcCap);
}

static VOID pc_sample_rest(VOID) {
    int i, k;
    for (i = 0; i < (int)BT360_CAP_REPORTS; i++) {
        const BT360_IPC_RAW_REPORT* e = &g_pcCap.reports[i];
        if (!e->used) continue;
        for (k = 0; k < (int)e->len; k++) {
            if (!g_pcSeen[i] || e->data[k] < g_pcMin[i][k]) g_pcMin[i][k] = e->data[k];
            if (!g_pcSeen[i] || e->data[k] > g_pcMax[i][k]) g_pcMax[i][k] = e->data[k];
        }
        g_pcSeen[i] = 1u;
    }
}

/* Counts the bytes now outside their rest range and, with out, lists them as " id=0x07 b6:00>10".
 * Noisy bytes (gyro, timers) are ignored; a report ID first seen on a press is compared with all zeros.
 * Bytes the descriptor calls constant (the battery of cheap pads) are listed but never count as a press. */
static int pc_changes(char* out, size_t cap) {
    static uint8_t kind[BT360_CAP_REPORT_MAX];
    int i, k, n = 0;
    if (out != NULL) out[0] = '\0';
    for (i = 0; i < (int)BT360_CAP_REPORTS; i++) {
        const BT360_IPC_RAW_REPORT* e = &g_pcCap.reports[i];
        int listed = 0;
        if (!e->used) continue;
        HidConst_Map(g_pcCap.desc, (g_pcCap.descLen < BT360_CAP_DESC_MAX) ? g_pcCap.descLen : BT360_CAP_DESC_MAX,
                     e->data[0], g_pcCap.hasReportIds, kind, sizeof(kind));
        for (k = 0; k < (int)e->len; k++) {
            int v  = e->data[k];
            int lo = g_pcSeen[i] ? g_pcMin[i][k] : ((k == 0 && g_pcCap.hasReportIds) ? v : 0);
            int hi = g_pcSeen[i] ? g_pcMax[i][k] : lo;
            int margin = (hi == lo) ? 0 : 8;
            if (hi - lo > 40 || (v >= lo - margin && v <= hi + margin)) continue;
            if (kind[k] != 1u) n++;
            if (out != NULL && listed < 8) {
                size_t pos = strlen(out);
                if (listed == 0) {
                    _snprintf_s(out + pos, cap - pos, _TRUNCATE, " id=0x%02X",
                                g_pcCap.hasReportIds ? (unsigned)e->data[0] : 0u);
                    pos = strlen(out);
                }
                _snprintf_s(out + pos, cap - pos, _TRUNCATE, " b%d:%02X>%02X", k, (unsigned)lo, (unsigned)v);
                listed++;
            }
        }
    }
    return n;
}

static VOID pc_record(VOID) {
    char diff[150];
    XINPUT_GAMEPAD raw;
    memset(&raw, 0, sizeof(raw));
    pc_changes(diff, sizeof(diff));
    if (g_ipc.GetRawPortState != NULL) g_ipc.GetRawPortState((DWORD)g_pcPort, &raw, NULL);
    /* what Blue360 already makes of it: a button that shows here maps fine today */
    _snprintf_s(g_pcLine[g_pcStep], sizeof(g_pcLine[0]), _TRUNCATE, "%-9s%s | xinput %04X lt%u rt%u lx%d ly%d rx%d ry%d",
                g_pcKey[g_pcStep], diff, (unsigned)raw.wButtons, (unsigned)raw.bLeftTrigger,
                (unsigned)raw.bRightTrigger, (int)raw.sThumbLX, (int)raw.sThumbLY, (int)raw.sThumbRX, (int)raw.sThumbRY);
}

static VOID pc_next(DWORD now) {
    g_pcStep++;
    g_pcTick    = now;
    g_pcHitTick = 0;
    g_pc        = (g_pcStep >= PC_STEPS) ? PC_CONFIRM : PC_PRESS;
}

/* Every frame while the wizard is open: polling also keeps the plugin's capture armed */
static VOID padcap_tick(VOID) {
    DWORD now = GetTickCount();
    if (g_pc == PC_NONE || g_pc == PC_CONFIRM) return;
    if (!pc_poll()) {
        g_pc = PC_NONE;
        play_sfx(SFX_ERROR);
        set_toast(L(S_NO_PAD_PORT));
        return;
    }
    if (g_pc == PC_BASE) {
        if (now - g_pcTick >= 1000u) pc_sample_rest();
        if (now - g_pcTick >= PC_BASE_MS) {
            g_pcStep = -1;
            pc_next(now);
        }
    } else if (g_pc == PC_PRESS) {
        if (pc_changes(NULL, 0) > 0) {
            if (g_pcHitTick == 0) {
                g_pcHitTick = now | 1u;
            } else if (now - g_pcHitTick >= PC_SETTLE_MS) {
                pc_record();
                g_pcFound++;
                play_sfx(SFX_CONFIRM);
                g_pc        = PC_RELEASE;
                g_pcTick    = now;
                g_pcHitTick = 0;
            }
        } else {
            g_pcHitTick = 0;
            if (now - g_pcTick >= PC_PRESS_MS) {
                _snprintf_s(g_pcLine[g_pcStep], sizeof(g_pcLine[0]), _TRUNCATE, "%-9s -", g_pcKey[g_pcStep]);
                play_sfx(SFX_FOCUS);
                pc_next(now);
            }
        }
    } else if (g_pc == PC_RELEASE) {
        if (pc_changes(NULL, 0) == 0) {
            if (g_pcHitTick == 0) g_pcHitTick = now | 1u;
            else if (now - g_pcHitTick >= 250u) pc_next(now);
        } else {
            g_pcHitTick = 0;
            if (now - g_pcTick >= 4000u) pc_next(now);
        }
    }
}

static VOID pc_appendf(size_t* pos, const char* fmt, ...) {
    va_list ap;
    if (*pos + 1u >= sizeof(g_report)) return;
    va_start(ap, fmt);
    _vsnprintf_s(g_report + *pos, sizeof(g_report) - *pos, _TRUNCATE, fmt, ap);
    va_end(ap);
    *pos += strlen(g_report + *pos);
}

static DWORD pc_build_report(VOID) {
    const BT360_IPC_RAW_CAPTURE* c = &g_pcCap;
    int    i, k, n = (c->descLen < BT360_CAP_DESC_MAX) ? (int)c->descLen : (int)BT360_CAP_DESC_MAX;
    size_t pos = 0;
    char   dev[40];

    if (c->isUsb) {
        _snprintf_s(dev, sizeof(dev), _TRUNCATE, "usb VID=%02X%02X PID=%02X%02X",
                    c->deviceId[2], c->deviceId[3], c->deviceId[4], c->deviceId[5]);
    } else { /* the first half only names the manufacturer */
        _snprintf_s(dev, sizeof(dev), _TRUNCATE, "bluetooth %02X:%02X:%02X:xx:xx:xx",
                    c->deviceId[0], c->deviceId[1], c->deviceId[2]);
    }
    g_report[0] = '\0';
    pc_appendf(&pos, "Blue360 report\nkind: controller\nversion: %s\npad: %.47s\npad_type: %u\ndevice: %s\n"
               "found: %d/%d\nlang: %d\n\n", BLUE360_VERSION, c->name, (unsigned)c->padType, dev,
               g_pcFound, PC_STEPS, g_langSetting);
    pc_appendf(&pos, "descriptor %u bytes%s:\n", (unsigned)c->descLen,
               (c->descLen > BT360_CAP_DESC_MAX) ? " (cut)" : "");
    for (k = 0; k < n; k++) pc_appendf(&pos, (k % 32 == 31 || k == n - 1) ? "%02X\n" : "%02X ", (unsigned)c->desc[k]);
    pc_appendf(&pos, "\nat rest (min~max):\n");
    for (i = 0; i < (int)BT360_CAP_REPORTS; i++) {
        const BT360_IPC_RAW_REPORT* e = &c->reports[i];
        if (!e->used) continue;
        pc_appendf(&pos, "%s len=%u count=%u:", g_pcSeen[i] ? "rest" : "new ", (unsigned)e->len, (unsigned)e->count);
        for (k = 0; k < (int)e->len; k++) {
            if (!g_pcSeen[i])                       pc_appendf(&pos, " %02X", (unsigned)e->data[k]);
            else if (g_pcMin[i][k] == g_pcMax[i][k]) pc_appendf(&pos, " %02X", (unsigned)g_pcMin[i][k]);
            else pc_appendf(&pos, " %02X~%02X", (unsigned)g_pcMin[i][k], (unsigned)g_pcMax[i][k]);
        }
        pc_appendf(&pos, "\n");
    }
    pc_appendf(&pos, "\nsteps (byte:rest>pressed):\n");
    for (i = 0; i < PC_STEPS; i++) pc_appendf(&pos, "%s\n", g_pcLine[i]);
    return (DWORD)pos;
}

static VOID padcap_input(const XINPUT_GAMEPAD* cur, const XINPUT_GAMEPAD* prev) {
    WORD pressed = (WORD)(cur->wButtons & (~prev->wButtons));
    if (g_pc == PC_INTRO) {
        if (pressed & XINPUT_GAMEPAD_A) {
            g_pc     = PC_BASE;
            g_pcTick = GetTickCount();
            play_sfx(SFX_CONFIRM);
        } else if (pressed & XINPUT_GAMEPAD_B) {
            g_pc = PC_NONE;
            play_sfx(SFX_BACK);
        }
    } else if (g_pc == PC_CONFIRM) {
        if (pressed & XINPUT_GAMEPAD_A) {
            if (Upd_StartReport(g_report, pc_build_report())) {
                g_pc    = PC_NONE;
                g_repUi = 2;
                play_sfx(SFX_CONFIRM);
            } else {
                play_sfx(SFX_ERROR); /* an update check is using the network: try again in a moment */
            }
        } else if (pressed & XINPUT_GAMEPAD_B) {
            g_pc = PC_NONE;
            play_sfx(SFX_BACK);
        }
    }
    /* the other phases ignore input: the pad's own buttons are what is being recorded */
}

static VOID draw_padcap_modal(VOID) {
    float mw = 640.0f, mh = 300.0f;
    float mx = (UI_VIRTUAL_W - mw) * 0.5f;
    float my = (UI_VIRTUAL_H - mh) * 0.5f;
    DWORD now = GetTickCount();
    int   shown = (g_pcStep < 0) ? 1 : ((g_pcStep >= PC_STEPS) ? PC_STEPS : g_pcStep + 1);

    Ui_FillRect(0.0f, 0.0f, UI_VIRTUAL_W, UI_VIRTUAL_H, 0xB8080A0Du);
    Ui_FillRect(mx, my, mw, mh, T->modalBg);
    Ui_DrawBorder(mx, my, mw, mh, 2.0f, XCOL_GREEN);
    Ui_DrawTextF(UI_FONT_TITLE, mx + 28.0f, my + 22.0f, T->modalText, L(S_SNAP_TITLE_FMT),
                 (g_pc == PC_INTRO || g_pc == PC_BASE) ? 0 : shown, PC_STEPS);

    if (g_pc == PC_INTRO || g_pc == PC_CONFIRM) {
        if (g_pc == PC_INTRO) Ui_DrawText(UI_FONT_BODY, mx + 28.0f, my + 66.0f, T->modalSub, L(S_SNAP_INTRO));
        else Ui_DrawTextF(UI_FONT_BODY, mx + 28.0f, my + 66.0f, T->modalSub, L(S_SNAP_DONE_FMT), g_pcFound, PC_STEPS);
        Ui_DrawXboxBtn(mx + 28.0f, my + mh - 56.0f, 26.0f, "A", XCOL_LIME);
        Ui_DrawText(UI_FONT_BODY, mx + 62.0f, my + mh - 56.0f, T->modalText,
                    (g_pc == PC_INTRO) ? L(S_WIZ_START) : L(S_REP_SEND));
        Ui_DrawXboxBtn(mx + 240.0f, my + mh - 56.0f, 26.0f, "B", XCOL_RED);
        Ui_DrawText(UI_FONT_BODY, mx + 274.0f, my + mh - 56.0f, T->modalText, L(S_UPD_LATER));
        return;
    }
    if (g_pc == PC_BASE) {
        Ui_DrawText(UI_FONT_BODY, mx + 28.0f, my + 86.0f, T->modalSub, L(S_SNAP_RELEASE));
        draw_busy_dots(mx + mw * 0.5f - 20.0f, my + 160.0f, XCOL_GREEN);
        return;
    }
    Ui_FillRect(mx + 28.0f, my + 60.0f, mw - 56.0f, 10.0f, T->badgeBg);
    Ui_FillRect(mx + 28.0f, my + 60.0f, (mw - 56.0f) * (float)shown / (float)PC_STEPS, 10.0f, XCOL_GREEN);
    Ui_DrawText(UI_FONT_BODY, mx + 28.0f, my + 86.0f, T->modalSub, L(S_SNAP_PRESS));
    Ui_DrawTextCenter(UI_FONT_PIVOT, mx + mw * 0.5f, my + 128.0f, (g_pc == PC_RELEASE) ? XCOL_LIME : XCOL_GREEN,
                      pc_label(g_pcStep));
    if (g_pc == PC_RELEASE) {
        Ui_DrawTextCenter(UI_FONT_CAPTION, mx + mw * 0.5f, my + 200.0f, T->modalSub, L(S_SNAP_RELEASE));
    } else {
        char buf[96];
        DWORD left = (now - g_pcTick < PC_PRESS_MS) ? (PC_PRESS_MS - (now - g_pcTick) + 999u) / 1000u : 0u;
        _snprintf_s(buf, sizeof(buf), _TRUNCATE, L(S_SNAP_SKIP_FMT), (unsigned)left);
        Ui_DrawTextCenter(UI_FONT_CAPTION, mx + mw * 0.5f, my + 200.0f, T->modalSub, buf);
    }
}

static VOID draw_report_modal(VOID) {
    float mw = 620.0f, mh = 300.0f;
    float mx = (UI_VIRTUAL_W - mw) * 0.5f;
    float my = (UI_VIRTUAL_H - mh) * 0.5f;
    REP_STATE s = Upd_ReportState();
    BOOL failed = (g_repUi == 2 && s == REP_FAILED);
    char msg[160];

    Ui_FillRect(0.0f, 0.0f, UI_VIRTUAL_W, UI_VIRTUAL_H, 0xB8080A0Du);
    Ui_FillRect(mx, my, mw, mh, T->modalBg);
    Ui_DrawBorder(mx, my, mw, mh, 2.0f, failed ? XCOL_RED : XCOL_GREEN);
    Ui_DrawText(UI_FONT_TITLE, mx + 28.0f, my + 24.0f, T->modalText, L(S_OPT_REPORT));

    if (g_repUi == 1) {
        Ui_DrawText(UI_FONT_BODY, mx + 28.0f, my + 66.0f, T->modalSub, L(S_REP_CONSENT));
        Ui_DrawXboxBtn(mx + 28.0f, my + mh - 56.0f, 26.0f, "A", XCOL_LIME);
        Ui_DrawText(UI_FONT_BODY, mx + 62.0f, my + mh - 56.0f, T->modalText, L(S_REP_SEND));
        Ui_DrawXboxBtn(mx + 240.0f, my + mh - 56.0f, 26.0f, "B", XCOL_RED);
        Ui_DrawText(UI_FONT_BODY, mx + 274.0f, my + mh - 56.0f, T->modalText, L(S_UPD_LATER));
        return;
    }
    if (s == REP_SENDING) {
        _snprintf_s(msg, sizeof(msg), _TRUNCATE, "%s%.*s", L(S_REP_SENDING), (int)((GetTickCount() / 350u) % 4u), "...");
        Ui_DrawText(UI_FONT_BODY, mx + 28.0f, my + 66.0f, T->modalSub, msg);
        return;
    }
    if (s == REP_SENT) {
        _snprintf_s(msg, sizeof(msg), _TRUNCATE, L(S_REP_SENT_FMT), Upd_ReportId());
        Ui_DrawText(UI_FONT_BODY, mx + 28.0f, my + 66.0f, T->modalSub, msg);
    } else {
        Ui_DrawText(UI_FONT_BODY, mx + 28.0f, my + 66.0f, T->modalSub, L(S_REP_FAIL));
        Ui_DrawText(UI_FONT_CAPTION, mx + 28.0f, my + 170.0f, T->modalSub, Upd_Error());
    }
    Ui_DrawXboxBtn(mx + 28.0f, my + mh - 56.0f, 26.0f, "A", XCOL_LIME);
    Ui_DrawText(UI_FONT_BODY, mx + 62.0f, my + mh - 56.0f, T->modalText, L(S_UPD_OK));
}

/* --- SCREEN 6: Opciones y sistema --- */
/* Update dialog: shown over any screen when the background check found a newer signed release */
static BOOL g_updDismissed = FALSE;
static BOOL g_updAcked     = FALSE;
static BOOL g_updManual    = FALSE; /* "Buscar actualizaciones" pressed: show the result in Options */

static BOOL update_modal_active(VOID) {
    UPD_STATE s = Upd_GetState();
    if (s == UPD_AVAILABLE) return !g_updDismissed;
    if (s == UPD_DOWNLOADING) return TRUE;
    return (s == UPD_DONE || s == UPD_FAILED) && !g_updAcked;
}

/* Busy panel while the USB copy runs, so a slow stick never looks like a freeze */
static VOID draw_log_copy_overlay(VOID) {
    float mw = 460.0f, mh = 120.0f;
    float mx = (UI_VIRTUAL_W - mw) * 0.5f;
    float my = (UI_VIRTUAL_H - mh) * 0.5f;
    float track = mw - 56.0f, seg = 110.0f;
    DWORD t = GetTickCount();
    float pos = (float)(t % 1400u) / 1400.0f * (track + seg) - seg; /* slides left to right, clipped below */
    float x0 = (pos < 0.0f) ? 0.0f : pos;
    float x1 = (pos + seg > track) ? track : pos + seg;
    char  msg[96];

    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "%s%.*s", L(S_T_LOG_SAVING), (int)((t / 350u) % 4u), "...");
    Ui_FillRect(0.0f, 0.0f, UI_VIRTUAL_W, UI_VIRTUAL_H, 0x80080A0Du);
    Ui_FillRect(mx, my, mw, mh, T->modalBg);
    Ui_DrawBorder(mx, my, mw, mh, 2.0f, XCOL_GREEN);
    Ui_DrawText(UI_FONT_BODY, mx + 28.0f, my + 26.0f, T->modalText, msg);
    Ui_FillRect(mx + 28.0f, my + 78.0f, track, 10.0f, 0x33FFFFFFu);
    if (x1 > x0) Ui_FillRect(mx + 28.0f + x0, my + 78.0f, x1 - x0, 10.0f, XCOL_GREEN);
}

/* "A Restart now   B Not now", shared by the install and update dialogs */
static VOID draw_restart_buttons(float mx, float by) {
    Ui_DrawXboxBtn(mx + 28.0f, by, 26.0f, "A", XCOL_LIME);
    Ui_DrawText(UI_FONT_BODY, mx + 62.0f, by, T->modalText, L(S_RESTART_NOW));
    Ui_DrawXboxBtn(mx + 280.0f, by, 26.0f, "B", XCOL_RED);
    Ui_DrawText(UI_FONT_BODY, mx + 314.0f, by, T->modalText, L(S_UPD_LATER));
}

static VOID update_modal_input(const XINPUT_GAMEPAD* cur, const XINPUT_GAMEPAD* prev) {
    WORD pressed = (WORD)(cur->wButtons & (~prev->wButtons));
    UPD_STATE s = Upd_GetState();
    if (s == UPD_AVAILABLE) {
        if (pressed & XINPUT_GAMEPAD_A) { Upd_StartInstall(); play_sfx(SFX_CONFIRM); }
        else if (pressed & XINPUT_GAMEPAD_B) { g_updDismissed = TRUE; play_sfx(SFX_BACK); }
    } else if (s == UPD_DONE && (pressed & XINPUT_GAMEPAD_A)) {
        play_sfx(SFX_CONFIRM);
        Inst_Reboot();
    } else if ((s == UPD_DONE || s == UPD_FAILED) && (pressed & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B))) {
        g_updAcked = TRUE;
        play_sfx(SFX_CONFIRM);
    }
}

/* Copies src into dst breaking lines at spaces so none is wider than maxW; returns the line count. */
static int wrap_text(UINT font, const char* src, float maxW, char* dst, size_t cap) {
    size_t n = 0, lineStart = 0, lastSpace = (size_t)-1;
    int lines = 1;
    for (; *src != '\0' && n + 1 < cap; src++) {
        char c = *src;
        dst[n] = c;
        dst[n + 1] = '\0';
        if (c == '\n') { lineStart = n + 1; lastSpace = (size_t)-1; lines++; }
        else {
            if (c == ' ') lastSpace = n;
            if (lastSpace != (size_t)-1 && lastSpace >= lineStart && Ui_MeasureText(font, dst + lineStart) > maxW) {
                dst[lastSpace] = '\n';
                lineStart = lastSpace + 1;
                lastSpace = (size_t)-1;
                lines++;
            }
        }
        n++;
    }
    dst[n] = '\0';
    return lines;
}

static VOID draw_update_modal(VOID) {
    static char notes[1024];
    float mw = 620.0f, mh = 280.0f;
    float mx, my;
    UPD_STATE s = Upd_GetState();
    char title[96];

    if (s == UPD_AVAILABLE) {
        /* grow the box to fit the wrapped release notes (they overflowed in v3.2.4) */
        int lines = wrap_text(UI_FONT_BODY, Upd_Notes(), mw - 56.0f, notes, sizeof(notes));
        float need = 66.0f + (float)lines * Ui_GetFontLineHeight(UI_FONT_BODY) + 80.0f;
        if (need > mh) mh = (need < UI_VIRTUAL_H - 40.0f) ? need : UI_VIRTUAL_H - 40.0f;
    }
    mx = (UI_VIRTUAL_W - mw) * 0.5f;
    my = (UI_VIRTUAL_H - mh) * 0.5f;

    Ui_FillRect(0.0f, 0.0f, UI_VIRTUAL_W, UI_VIRTUAL_H, 0xB8080A0Du);
    Ui_FillRect(mx, my, mw, mh, T->modalBg);
    Ui_DrawBorder(mx, my, mw, mh, 2.0f, (s == UPD_FAILED) ? XCOL_RED : XCOL_GREEN);

    if (s == UPD_AVAILABLE) {
        _snprintf_s(title, sizeof(title), _TRUNCATE,
                    L(strcmp(Upd_NewVersion(), BLUE360_VERSION) == 0 ? S_UPD_REPAIR_FMT : S_UPD_TITLE_FMT), Upd_NewVersion());
        Ui_DrawText(UI_FONT_TITLE, mx + 28.0f, my + 24.0f, T->modalText, title);
        Ui_DrawText(UI_FONT_BODY, mx + 28.0f, my + 66.0f, T->modalSub, notes);
        Ui_DrawXboxBtn(mx + 28.0f, my + mh - 56.0f, 26.0f, "A", XCOL_LIME);
        Ui_DrawText(UI_FONT_BODY, mx + 62.0f, my + mh - 56.0f, T->modalText, L(S_UPD_UPDATE));
        Ui_DrawXboxBtn(mx + 240.0f, my + mh - 56.0f, 26.0f, "B", XCOL_RED);
        Ui_DrawText(UI_FONT_BODY, mx + 274.0f, my + mh - 56.0f, T->modalText, L(S_UPD_LATER));
    } else if (s == UPD_DOWNLOADING) {
        int pct = Upd_GetProgress();
        _snprintf_s(title, sizeof(title), _TRUNCATE, L(S_UPD_DL_FMT), pct);
        Ui_DrawText(UI_FONT_TITLE, mx + 28.0f, my + 24.0f, T->modalText, title);
        Ui_DrawText(UI_FONT_BODY, mx + 28.0f, my + 66.0f, T->modalSub, L(S_UPD_DL_BODY));
        Ui_FillRect(mx + 28.0f, my + 150.0f, mw - 56.0f, 14.0f, 0x33FFFFFFu);
        Ui_FillRect(mx + 28.0f, my + 150.0f, (mw - 56.0f) * (float)pct / 100.0f, 14.0f, XCOL_GREEN);
    } else {
        BOOL ok = (s == UPD_DONE);
        Ui_DrawText(UI_FONT_TITLE, mx + 28.0f, my + 24.0f, T->modalText, L(ok ? S_UPD_DONE_TITLE : S_UPD_FAIL_TITLE));
        Ui_DrawText(UI_FONT_BODY, mx + 28.0f, my + 66.0f, T->modalSub, L(ok ? S_UPD_DONE_BODY : S_UPD_FAIL_BODY));
        if (ok) {
            draw_restart_buttons(mx, my + mh - 56.0f);
            return;
        }
        Ui_DrawText(UI_FONT_CAPTION, mx + 28.0f, my + 150.0f, T->modalSub, Upd_Error());
        Ui_DrawXboxBtn(mx + 28.0f, my + mh - 56.0f, 26.0f, "A", XCOL_LIME);
        Ui_DrawText(UI_FONT_BODY, mx + 62.0f, my + mh - 56.0f, T->modalText, L(S_UPD_OK));
    }
}

/* Self-install dialog: shown at start when the plugin is not loaded but ships next to the app */
typedef enum { INSTUI_NONE = 0, INSTUI_OFFER, INSTUI_RESULT } INSTUI;
static INSTUI      g_instUi       = INSTUI_NONE;
static INST_RESULT g_instResult   = INST_OK;
static int         g_instDisabled = 0;

static VOID install_check_at_start(VOID) {
    if (g_ipc.loaded || !Inst_PluginBundled()) return;
    if (Inst_LaunchIniExists()) {
        g_instUi = INSTUI_OFFER;
    } else {
        g_instResult = INST_NO_LAUNCHINI;
        g_instUi     = INSTUI_RESULT;
    }
}

static VOID install_modal_input(const XINPUT_GAMEPAD* cur, const XINPUT_GAMEPAD* prev) {
    WORD pressed = (WORD)(cur->wButtons & (~prev->wButtons));
    if (g_instUi == INSTUI_OFFER) {
        if (pressed & XINPUT_GAMEPAD_A) {
            g_instResult = Inst_Install(&g_instDisabled);
            g_instUi     = INSTUI_RESULT;
            play_sfx(g_instResult == INST_OK ? SFX_CONFIRM : SFX_BACK);
        } else if (pressed & XINPUT_GAMEPAD_B) {
            g_instUi = INSTUI_NONE;
            play_sfx(SFX_BACK);
        }
    } else if (g_instResult == INST_OK && (pressed & XINPUT_GAMEPAD_A)) {
        play_sfx(SFX_CONFIRM);
        Inst_Reboot();
    } else if (pressed & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B)) {
        g_instUi = INSTUI_NONE;
        play_sfx(SFX_CONFIRM);
    }
}

static VOID draw_install_modal(VOID) {
    float mw = 620.0f, mh = 280.0f;
    float mx = (UI_VIRTUAL_W - mw) * 0.5f;
    float my = (UI_VIRTUAL_H - mh) * 0.5f;
    BOOL  ok = (g_instUi == INSTUI_OFFER || g_instResult == INST_OK);

    Ui_FillRect(0.0f, 0.0f, UI_VIRTUAL_W, UI_VIRTUAL_H, 0xB8080A0Du);
    Ui_FillRect(mx, my, mw, mh, T->modalBg);
    Ui_DrawBorder(mx, my, mw, mh, 2.0f, ok ? XCOL_GREEN : XCOL_RED);

    if (g_instUi == INSTUI_OFFER) {
        Ui_DrawText(UI_FONT_TITLE, mx + 28.0f, my + 24.0f, T->modalText, L(S_INST_TITLE));
        Ui_DrawText(UI_FONT_BODY, mx + 28.0f, my + 66.0f, T->modalSub, L(S_INST_BODY));
        Ui_DrawXboxBtn(mx + 28.0f, my + mh - 56.0f, 26.0f, "A", XCOL_LIME);
        Ui_DrawText(UI_FONT_BODY, mx + 62.0f, my + mh - 56.0f, T->modalText, L(S_INST_DO));
        Ui_DrawXboxBtn(mx + 240.0f, my + mh - 56.0f, 26.0f, "B", XCOL_RED);
        Ui_DrawText(UI_FONT_BODY, mx + 274.0f, my + mh - 56.0f, T->modalText, L(S_UPD_LATER));
        return;
    }
    if (g_instResult == INST_OK) {
        Ui_DrawText(UI_FONT_TITLE, mx + 28.0f, my + 24.0f, T->modalText, L(S_INST_DONE_TITLE));
        Ui_DrawText(UI_FONT_BODY, mx + 28.0f, my + 66.0f, T->modalSub, L(S_INST_DONE_BODY));
        if (g_instDisabled > 0) {
            char note[200];
            _snprintf_s(note, sizeof(note), _TRUNCATE, L(S_INST_DISABLED_FMT), g_instDisabled);
            Ui_DrawText(UI_FONT_CAPTION, mx + 28.0f, my + 120.0f, T->modalSub, note);
        }
        draw_restart_buttons(mx, my + mh - 56.0f);
        return;
    }
    {
        const char* why = (g_instResult == INST_NO_LAUNCHINI) ? L(S_INST_NO_DL)
                        : (g_instResult == INST_NO_SLOT)      ? L(S_INST_NO_SLOT)
                        :                                       L(S_INST_WRITE);
        Ui_DrawText(UI_FONT_TITLE, mx + 28.0f, my + 24.0f, T->modalText, L(S_INST_FAIL_TITLE));
        Ui_DrawText(UI_FONT_BODY, mx + 28.0f, my + 66.0f, T->modalSub, why);
    }
    Ui_DrawXboxBtn(mx + 28.0f, my + mh - 56.0f, 26.0f, "A", XCOL_LIME);
    Ui_DrawText(UI_FONT_BODY, mx + 62.0f, my + mh - 56.0f, T->modalText, L(S_UPD_OK));
}

/* --- Welcome wizard: first launch (until Hdd1:\blue360_welcome.done exists) or X in Options --- */
#define WELCOME_DONE_FILE   "Hdd1:\\blue360_welcome.done"
#define WIZ_START_FAIL_MS   15000u /* adapter accepted but the Bluetooth stack never started */
#define WIZ_GRACE_MS        3000u  /* let a just-plugged adapter finish matching before judging */
#define WIZ_NOTHING_HINT_MS 30000u
typedef enum { WIZ_NONE = 0, WIZ_WELCOME, WIZ_NOPLUGIN, WIZ_DONGLE, WIZ_OK, WIZ_MUSIC, WIZ_FAIL } WIZ_STEP;
static WIZ_STEP g_wiz = WIZ_NONE;
static DWORD    g_wizStepTick;
static int      g_wizFailWhy;           /* 1 = model not recognized, 2 = recognized but did not start */
static DWORD    g_wizBaseMatch, g_wizBaseSkip; /* plugin ticks already judged (Retry ignores them) */

static VOID wiz_goto(WIZ_STEP s) { g_wiz = s; g_wizStepTick = GetTickCount(); }

static VOID wiz_finish(VOID) {
    FILE* fp = fopen(WELCOME_DONE_FILE, "wb");
    if (fp != NULL) fclose(fp);
    g_wiz = WIZ_NONE;
}

static VOID wiz_start_at_launch(VOID) {
    if (GetFileAttributesA(WELCOME_DONE_FILE) != (DWORD)-1) install_check_at_start();
    else wiz_goto(WIZ_WELCOME);
}

static VOID wiz_dongle_start(BOOL retry) {
    /* first try also judges an adapter plugged in before power-on; Retry only judges new events */
    g_wizBaseMatch = retry ? g_usbDiag.matchTick : 0u;
    g_wizBaseSkip  = retry ? g_usbDiag.skipTick : 0u;
    wiz_goto(WIZ_DONGLE);
}

static VOID wiz_dongle_tick(VOID) {
    DWORD inStep = GetTickCount() - g_wizStepTick;
    BOOL  newMatch = (g_usbDiag.matchTick != 0u && g_usbDiag.matchTick != g_wizBaseMatch);
    BOOL  newSkip  = (g_usbDiag.skipTick != 0u && g_usbDiag.skipTick != g_wizBaseSkip);
    BOOL  noStart;
    if (g_status.btStackWorking) { wiz_goto(WIZ_OK); play_sfx(SFX_CONFIRM); return; }
    if (inStep < WIZ_GRACE_MS) return;
    noStart = (g_ipc.GetUsbDiag != NULL)
            ? (newMatch && g_usbDiag.nowTick - g_usbDiag.matchTick > WIZ_START_FAIL_MS)
            : (g_status.dongleReady && inStep > WIZ_START_FAIL_MS); /* older plugin: no diagnosis */
    if (noStart)                    g_wizFailWhy = 2;
    else if (newSkip && !newMatch)  g_wizFailWhy = 1;
    else return;
    wiz_goto(WIZ_FAIL);
    play_sfx(SFX_ERROR);
}

static const char* chip_name(uint16_t id, char* buf, size_t cap) {
    switch (id) {
    case 2:  return "Intel";
    case 10: return "CSR (Qualcomm)";
    case 15: return "Broadcom";
    case 29: return "Qualcomm";
    case 70: return "MediaTek";
    case 93: return "Realtek";
    case 0xFFFFu: return "?";
    default: _snprintf_s(buf, cap, _TRUNCATE, "id %u", (unsigned)id); return buf;
    }
}

static WORD compute_nav_repeat(const XINPUT_GAMEPAD* gp);

static VOID wizard_input(const XINPUT_GAMEPAD* cur, const XINPUT_GAMEPAD* prev) {
    WORD pressed = (WORD)(cur->wButtons & (~prev->wButtons));
    if (g_dirOpen) {
        dir_handle_input(pressed, compute_nav_repeat(cur));
        if (g_dirSaved && g_wiz == WIZ_MUSIC) {
            g_dirSaved = FALSE;
            wiz_finish();
        }
        return;
    }
    if (g_wiz == WIZ_DONGLE) wiz_dongle_tick();
    if (g_wiz == WIZ_WELCOME) {
        if (pressed & XINPUT_GAMEPAD_A) {
            play_sfx(SFX_CONFIRM);
            if (g_ipc.loaded) { wiz_dongle_start(FALSE); return; }
            install_check_at_start();
            /* the install dialog takes over; after its restart the wizard opens again */
            if (g_instUi != INSTUI_NONE) g_wiz = WIZ_NONE;
            else wiz_goto(WIZ_NOPLUGIN);
        } else if (pressed & XINPUT_GAMEPAD_B) { play_sfx(SFX_BACK); wiz_finish(); }
    } else if (g_wiz == WIZ_NOPLUGIN) {
        if (pressed & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B)) { play_sfx(SFX_CONFIRM); g_wiz = WIZ_NONE; }
    } else if (g_wiz == WIZ_DONGLE) {
        if (pressed & XINPUT_GAMEPAD_B) { play_sfx(SFX_BACK); wiz_finish(); }
    } else if (g_wiz == WIZ_OK) {
        if (pressed & XINPUT_GAMEPAD_A)      { play_sfx(SFX_CONFIRM); wiz_goto(WIZ_MUSIC); }
        else if (pressed & XINPUT_GAMEPAD_B) { play_sfx(SFX_BACK); wiz_finish(); }
    } else if (g_wiz == WIZ_MUSIC) {
        if (pressed & XINPUT_GAMEPAD_A)      { play_sfx(SFX_CONFIRM); music_folder_edit(); }
        else if (pressed & XINPUT_GAMEPAD_B) { play_sfx(SFX_BACK); wiz_finish(); }
    } else if (g_wiz == WIZ_FAIL) {
        if (pressed & XINPUT_GAMEPAD_A)      { play_sfx(SFX_CONFIRM); wiz_finish(); report_open(); }
        else if (pressed & XINPUT_GAMEPAD_X) { play_sfx(SFX_CONFIRM); wiz_dongle_start(TRUE); }
        else if (pressed & XINPUT_GAMEPAD_B) { play_sfx(SFX_BACK); wiz_finish(); }
    }
}

/* Full screen, drawn instead of the menu: the Blue360 icon and the two steps on the left, the current
 * step on the right, buttons in the usual bottom legend. */
static VOID draw_wiz_text(UINT font, float x, float y, float w, DWORD col, const char* s) {
    static char buf[768];
    wrap_text(font, s, w, buf, sizeof(buf));
    Ui_DrawText(font, x, y, col, buf);
}

static VOID draw_wiz_step(float x, float y, int num, const char* label, int state) {
    /* state: 0 pending, 1 current, 2 done, 3 failed */
    DWORD col = (state == 2) ? XCOL_GREEN : (state == 3) ? XCOL_RED : (state == 1) ? T->rowText : T->rowSub;
    char  n[4];
    if (state == 2) {
        Ui_DrawIcon(UI_ICON_CHECK, x, y + 2.0f, 26.0f, XCOL_GREEN);
    } else if (state == 3) {
        Ui_DrawIcon(UI_ICON_WARN, x, y + 2.0f, 26.0f, XCOL_RED);
    } else {
        _snprintf_s(n, sizeof(n), _TRUNCATE, "%d", num);
        Ui_FillRect(x, y + 2.0f, 26.0f, 26.0f, (state == 1) ? XCOL_GREEN : 0xFFB8BEC3u);
        Ui_DrawTextCenter(UI_FONT_CAPTION, x + 13.0f, y + 5.0f, 0xFFFFFFFFu, n);
    }
    Ui_DrawText(UI_FONT_BODY, x + 40.0f, y, col, label);
}

static VOID draw_wizard(VOID) {
    float lx = PANEL_X, rx = RIGHT_X + 32.0f, rw = RIGHT_W - 64.0f;
    char  msg[256], chip[16];
    const char* title;
    LEGEND_ITEM leg[3];
    int   nleg = 0;
    int   s2 = (g_wiz == WIZ_OK || g_wiz == WIZ_MUSIC) ? 2 : (g_wiz == WIZ_FAIL) ? 3 : (g_wiz == WIZ_DONGLE) ? 1 : 0;
    int   s3 = (g_wiz == WIZ_MUSIC) ? 1 : 0;

    draw_system_shell(L(S_WIZ_TITLE));
    /* W1 layout: green Xbox Focus brand blade on the left, clean ivory settings panel on the right */
    Ui_FillGradRect(lx, PANEL_Y, LEFT_W, PANEL_H, T->focusTop, T->focusBot);
    Ui_FillGradRect(lx, PANEL_Y, LEFT_W, 210.0f, 0x1AFFFFFFu, 0x00FFFFFFu);
    Ui_FillGradRect(RIGHT_X, PANEL_Y, RIGHT_W, PANEL_H, T->leftTop, T->leftBot);

    /* Left: enlarged transparent stacked 3D brand lockup + version directly on green blade */
    {
        float lw = (float)UI_COLOR_LOGO_W;
        float lh = (float)UI_COLOR_LOGO_H;
        Ui_DrawColorLogoRect(lx + (LEFT_W - lw) * 0.5f, PANEL_Y + 46.0f, lw, lh, 0xFFFFFFFFu);
    }
    Ui_DrawTextCenter(UI_FONT_CAPTION, lx + LEFT_W * 0.5f, PANEL_Y + 402.0f, 0xE6FFFFFFu, "v" BLUE360_VERSION);
    Ui_DrawTextCenter(UI_FONT_CAPTION, lx + LEFT_W * 0.5f, PANEL_Y + 424.0f, 0xFFFFFFFFu, L(S_BYLINE));

    /* Right: the current step (dark ink on ivory panel) */
    title = (g_wiz == WIZ_WELCOME) ? L(S_WIZ_TITLE) : (g_wiz == WIZ_NOPLUGIN) ? L(S_WIZ_STEP1)
          : (g_wiz == WIZ_DONGLE) ? L(S_WIZ_DONGLE_TITLE) : (g_wiz == WIZ_OK) ? L(S_WIZ_OK_TITLE)
          : (g_wiz == WIZ_MUSIC) ? L(S_WIZ_MUSIC_TITLE) : L(S_WIZ_FAIL_TITLE);
    draw_wiz_text(UI_FONT_TITLE, rx, PANEL_Y + 34.0f, rw, T->rowText, title);
    Ui_FillRect(rx, PANEL_Y + 110.0f, rw, 1.0f, T->ruleCol);

    if (g_wiz == WIZ_WELCOME) {
        draw_wiz_text(UI_FONT_BODY, rx, PANEL_Y + 128.0f, rw, T->rowSub, L(S_WIZ_WELCOME));
        Ui_FillRect(rx, PANEL_Y + 292.0f, rw, 1.0f, T->ruleCol);
        Ui_DrawText(UI_FONT_CAPTION, rx, PANEL_Y + 306.0f, T->rowSub, L(S_WIZ_HELLO));
        draw_wiz_step(rx, PANEL_Y + 338.0f, 1, L(S_WIZ_STEP1), g_ipc.loaded ? 2 : 0);
        draw_wiz_step(rx, PANEL_Y + 380.0f, 2, L(S_WIZ_STEP2), s2);
        draw_wiz_step(rx, PANEL_Y + 422.0f, 3, L(S_WIZ_STEP3), s3);
        leg[nleg].kind = LEG_A; leg[nleg].key = "A"; leg[nleg].label = L(S_WIZ_START); nleg++;
        leg[nleg].kind = LEG_B; leg[nleg].key = "B"; leg[nleg].label = L(S_WIZ_SKIP);  nleg++;
    } else if (g_wiz == WIZ_NOPLUGIN) {
        draw_wiz_text(UI_FONT_BODY, rx, PANEL_Y + 128.0f, rw, T->rowSub, L(S_WIZ_NOPLUGIN));
        Ui_FillRect(rx, PANEL_Y + 300.0f, rw, 1.0f, T->ruleCol);
        Ui_DrawText(UI_FONT_CAPTION, rx, PANEL_Y + 318.0f, T->rowSub, L(S_WIZ_HELLO));
        draw_wiz_step(rx, PANEL_Y + 352.0f, 1, L(S_WIZ_STEP1), 3);
        draw_wiz_step(rx, PANEL_Y + 400.0f, 2, L(S_WIZ_STEP2), 0);
        leg[nleg].kind = LEG_A; leg[nleg].key = "A"; leg[nleg].label = L(S_UPD_OK); nleg++;
    } else if (g_wiz == WIZ_DONGLE) {
        DWORD t = GetTickCount();
        draw_wiz_text(UI_FONT_BODY, rx, PANEL_Y + 128.0f, rw, T->rowSub, L(S_WIZ_DONGLE));
        Ui_DrawIcon(UI_ICON_BLUETOOTH, rx, PANEL_Y + 262.0f, 30.0f, XCOL_GREEN);
        _snprintf_s(msg, sizeof(msg), _TRUNCATE, "%s%.*s", L(S_WIZ_WAITING), (int)((t / 350u) % 4u), "...");
        Ui_DrawText(UI_FONT_BODY, rx + 42.0f, PANEL_Y + 264.0f, XCOL_GREEN, msg);
        if (t - g_wizStepTick > WIZ_NOTHING_HINT_MS) {
            draw_wiz_text(UI_FONT_CAPTION, rx, PANEL_Y + 320.0f, rw, T->rowSub, L(S_WIZ_NOTHING));
        }
        leg[nleg].kind = LEG_B; leg[nleg].key = "B"; leg[nleg].label = L(S_WIZ_SKIP); nleg++;
    } else if (g_wiz == WIZ_OK) {
        _snprintf_s(msg, sizeof(msg), _TRUNCATE, L(S_WIZ_OK_FMT),
                    chip_name(g_ipc.GetUsbDiag ? g_usbDiag.hciManufacturer : 0xFFFFu, chip, sizeof(chip)));
        draw_wiz_text(UI_FONT_BODY, rx, PANEL_Y + 128.0f, rw, T->rowSub, msg);
        Ui_FillRect(rx, PANEL_Y + 292.0f, rw, 1.0f, T->ruleCol);
        Ui_DrawText(UI_FONT_CAPTION, rx, PANEL_Y + 306.0f, T->rowSub, L(S_WIZ_HELLO));
        draw_wiz_step(rx, PANEL_Y + 338.0f, 1, L(S_WIZ_STEP1), 2);
        draw_wiz_step(rx, PANEL_Y + 380.0f, 2, L(S_WIZ_STEP2), 2);
        draw_wiz_step(rx, PANEL_Y + 422.0f, 3, L(S_WIZ_STEP3), 0);
        leg[nleg].kind = LEG_A; leg[nleg].key = "A"; leg[nleg].label = L(S_WIZ_STEP3); nleg++;
        leg[nleg].kind = LEG_B; leg[nleg].key = "B"; leg[nleg].label = L(S_WIZ_DONE);  nleg++;
    } else if (g_wiz == WIZ_MUSIC) {
        _snprintf_s(msg, sizeof(msg), _TRUNCATE, L(S_WIZ_MUSIC_FMT), g_musicFolder);
        draw_wiz_text(UI_FONT_BODY, rx, PANEL_Y + 128.0f, rw, T->rowSub, msg);
        Ui_FillRect(rx, PANEL_Y + 292.0f, rw, 1.0f, T->ruleCol);
        Ui_DrawText(UI_FONT_CAPTION, rx, PANEL_Y + 306.0f, T->rowSub, L(S_WIZ_HELLO));
        draw_wiz_step(rx, PANEL_Y + 338.0f, 1, L(S_WIZ_STEP1), 2);
        draw_wiz_step(rx, PANEL_Y + 380.0f, 2, L(S_WIZ_STEP2), 2);
        draw_wiz_step(rx, PANEL_Y + 422.0f, 3, L(S_WIZ_STEP3), 1);
        leg[nleg].kind = LEG_A; leg[nleg].key = "A"; leg[nleg].label = L(S_WIZ_CHOOSE); nleg++;
        leg[nleg].kind = LEG_B; leg[nleg].key = "B"; leg[nleg].label = L(S_WIZ_SKIP);   nleg++;
    } else {
        if (g_wizFailWhy == 1) {
            _snprintf_s(msg, sizeof(msg), _TRUNCATE, L(S_WIZ_FAIL_REJECT_FMT),
                        (unsigned)g_usbDiag.skipVid, (unsigned)g_usbDiag.skipPid);
        } else {
            _snprintf_s(msg, sizeof(msg), _TRUNCATE, L(S_WIZ_FAIL_START_FMT),
                        (unsigned)g_status.dongleVid, (unsigned)g_status.donglePid);
        }
        draw_wiz_text(UI_FONT_BODY, rx, PANEL_Y + 128.0f, rw, T->rowSub, msg);
        draw_wiz_text(UI_FONT_BODY, rx, PANEL_Y + 250.0f, rw, T->rowText, L(S_WIZ_FAIL_ASK));
        leg[nleg].kind = LEG_A; leg[nleg].key = "A"; leg[nleg].label = L(S_OPT_REPORT_SHORT); nleg++;
        leg[nleg].kind = LEG_X; leg[nleg].key = "X"; leg[nleg].label = L(S_WIZ_RETRY);        nleg++;
        leg[nleg].kind = LEG_B; leg[nleg].key = "B"; leg[nleg].label = L(S_WIZ_SKIP);         nleg++;
    }
    if (g_dirOpen) {
        draw_dir_browser();
        return;
    }
    draw_legend(leg, nleg);
}

/* Options (flat list) and Help and reports (by problem) share this screen: g_optGroup picks the list */
#define GUIDE_OFF_FLAG_PATH   "Hdd1:\\bt360_singuia.flag"
#define GUIDE_CRASH_FLAG_PATH "Hdd1:\\bt360_guia.flag"
#define GUIDE_CRASH_FLAG2_PATH "Hdd1:\\bt360_guia2.flag"

static BOOL guide_menu_enabled(VOID) {
    return (GetFileAttributesA(GUIDE_OFF_FLAG_PATH) == (DWORD)-1) ? TRUE : FALSE;
}

static VOID guide_menu_set(BOOL enable) {
    if (enable) {
        DeleteFileA(GUIDE_OFF_FLAG_PATH);
        DeleteFileA(GUIDE_CRASH_FLAG_PATH);
        DeleteFileA(GUIDE_CRASH_FLAG2_PATH);
    } else {
        FILE* fp = fopen(GUIDE_OFF_FLAG_PATH, "wb");
        if (fp != NULL) fclose(fp);
    }
}

typedef enum {
    OI_LANG = 0, OI_SFX, OI_PREF_AUDIO, OI_AUTORC, OI_GUIDE_MENU, OI_GUIDE, OI_SHORTCUTS, OI_REPORT, OI_LOG,
    OI_UPD, OI_ABOUT, OI_QUIT, OI_PADCAP, OI_G_HELP
} OPT_ITEM;
static const BYTE g_optTop[]  = { OI_LANG, OI_SFX, OI_PREF_AUDIO, OI_AUTORC, OI_GUIDE_MENU, OI_UPD, OI_ABOUT, OI_QUIT };
static const BYTE g_optHelp[] = { OI_PADCAP, OI_REPORT, OI_LOG, OI_GUIDE, OI_SHORTCUTS };
static int g_optGroup = -1; /* -1 Options, OI_G_HELP Help and reports */

static const BYTE* opt_list(int* count) {
    if (g_optGroup == OI_G_HELP) { *count = (int)sizeof(g_optHelp); return g_optHelp; }
    *count = (int)sizeof(g_optTop);
    return g_optTop;
}

static int opt_current(VOID) {
    int n;
    const BYTE* list = opt_list(&n);
    if (g_optSel >= n) g_optSel = n - 1;
    return list[g_optSel];
}

static const char* opt_title(int item) {
    switch (item) {
    case OI_LANG:       return L(S_OPT_LANG);
    case OI_SFX:        return L(S_OPT_SFX);
    case OI_PREF_AUDIO: return L(S_OPT_PREF_AUDIO);
    case OI_AUTORC:     return L(S_OPT_AUTORC);
    case OI_GUIDE_MENU: return L(S_OPT_GUIDE_MENU);
    case OI_GUIDE:      return L(S_WIZ_GUIDE);
    case OI_SHORTCUTS:  return L(S_OPT_SHORTCUTS);
    case OI_REPORT:     return L(S_OPT_OTHER);
    case OI_PADCAP:     return L(S_OPT_PADCAP);
    case OI_LOG:        return L(S_OPT_LOG);
    case OI_UPD:        return L(S_OPT_UPD);
    case OI_ABOUT:      return L(S_OPT_ABOUT);
    default:            return L(S_OPT_QUIT);
    }
}

static UINT opt_icon(int item) {
    switch (item) {
    case OI_SFX:        return g_sfxEnabled ? UI_ICON_SPEAKER : UI_ICON_MUTE;
    case OI_PREF_AUDIO: return UI_ICON_HEADPHONES;
    case OI_AUTORC:     return UI_ICON_BLUETOOTH;
    case OI_GUIDE_MENU: return UI_ICON_PAD_XBOX;
    case OI_GUIDE:      return UI_ICON_CHECK;
    case OI_SHORTCUTS:  return UI_ICON_PAD_XBOX;
    case OI_PADCAP:     return UI_ICON_GAMEPAD;
    case OI_REPORT:     return UI_ICON_WARN;
    case OI_LOG:        return UI_ICON_USB;
    case OI_UPD:        return UI_ICON_SEARCH;
    case OI_QUIT:       return UI_ICON_EXIT;
    default:            return UI_ICON_SETTINGS;
    }
}

static VOID draw_screen_options(VOID) {
    float ox = g_slideAnim;
    float px = PANEL_X + ox;
    float rx = px + LEFT_W + 32.0f;
    float rw = RIGHT_W - 64.0f;
    LEGEND_ITEM leg[2];
    int   i, n, cur = opt_current();
    const BYTE* list = opt_list(&n);

    static const char* const langNames[4] = { NULL, "Español", "English", "Português" };
    const char* langVal = (g_langSetting >= 1 && g_langSetting <= 3) ? langNames[g_langSetting] : L(S_LANG_AUTO);
    char langBuf[40];
    char prefName[BT360_IPC_NAME_LEN + 8];
    char prefShort[24];

    draw_system_shell(L(g_optGroup < 0 ? S_ROOT_LBL_7 : S_ROOT_LBL_6));
    draw_split_container(ox);

    _snprintf_s(langBuf, sizeof(langBuf), _TRUNCATE, "< %s >", langVal);
    pref_audio_label(prefName, sizeof(prefName));
    /* Row value is narrow: Automatic shows its short word, long headset names are cut */
    if (pref_audio_is_auto()) {
        _snprintf_s(prefShort, sizeof(prefShort), _TRUNCATE, "< %s >", L(S_LANG_AUTO));
    } else if (strlen(prefName) > 14u) {
        _snprintf_s(prefShort, sizeof(prefShort), _TRUNCATE, "< %.12s... >", prefName);
    } else {
        _snprintf_s(prefShort, sizeof(prefShort), _TRUNCATE, "< %s >", prefName);
    }
    for (i = 0; i < n; i++) {
        int it = list[i];
        const char* val = (it == OI_LANG) ? langBuf
                        : (it == OI_SFX) ? (g_sfxEnabled ? L(S_OPT_ON) : L(S_OPT_OFF))
                        : (it == OI_PREF_AUDIO) ? prefShort
                        : (it == OI_AUTORC) ? (g_audioAutoReconnect ? L(S_OPT_YES) : L(S_OPT_NO))
                        : (it == OI_GUIDE_MENU) ? (guide_menu_enabled() ? L(S_OPT_YES) : L(S_OPT_NO))
                        : (it == OI_ABOUT) ? "v" BLUE360_VERSION
                        : (it == OI_PADCAP && generic_pad_port() >= 0) ? "!"
                        : (it == OI_REPORT && adapter_stuck()) ? "!" : "";
        draw_settings_row(px, PANEL_Y + (float)i * ROW_H, LEFT_W, opt_icon(it), opt_title(it), val, (g_optSel == i));
    }

    /* Dynamic right panel matching selected option */
    if (cur == OI_SFX) {
        Ui_DrawText(UI_FONT_TITLE, rx, PANEL_Y + 34.0f, T->rightText, L(S_OPT_SFX));
        Ui_FillRect(rx, PANEL_Y + 72.0f, rw, 1.0f, 0x44FFFFFFu);
        Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 90.0f, T->rightSub, L(S_OPT_SFX_DESC));
    } else if (cur == OI_LANG) {
        Ui_DrawText(UI_FONT_TITLE, rx, PANEL_Y + 34.0f, T->rightText, L(S_OPT_LANG));
        Ui_FillRect(rx, PANEL_Y + 72.0f, rw, 1.0f, 0x44FFFFFFu);
        Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 90.0f, T->rightSub, L(S_OPT_LANG_DESC));
        Ui_DrawText(UI_FONT_TITLE, rx, PANEL_Y + 186.0f, XCOL_LIME, langVal);
    } else if (cur == OI_PREF_AUDIO) {
        Ui_DrawText(UI_FONT_TITLE, rx, PANEL_Y + 34.0f, T->rightText, L(S_OPT_PREF_AUDIO));
        Ui_FillRect(rx, PANEL_Y + 72.0f, rw, 1.0f, 0x44FFFFFFu);
        Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 90.0f, T->rightSub, L(S_OPT_PREF_DESC));
        Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 186.0f, XCOL_LIME, prefName);
    } else if (cur == OI_AUTORC) {
        Ui_DrawText(UI_FONT_TITLE, rx, PANEL_Y + 34.0f, T->rightText, L(S_OPT_AUTORC_TITLE));
        Ui_FillRect(rx, PANEL_Y + 72.0f, rw, 1.0f, 0x44FFFFFFu);
        Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 90.0f, T->rightSub, L(S_OPT_AUTORC_DESC));
        Ui_DrawText(UI_FONT_TITLE, rx, PANEL_Y + 250.0f, XCOL_LIME, g_audioAutoReconnect ? L(S_OPT_YES) : L(S_OPT_NO));
    } else if (cur == OI_GUIDE_MENU) {
        BOOL gOn = guide_menu_enabled();
        Ui_DrawText(UI_FONT_TITLE, rx, PANEL_Y + 34.0f, T->rightText, L(S_OPT_GUIDE_MENU));
        Ui_FillRect(rx, PANEL_Y + 72.0f, rw, 1.0f, 0x44FFFFFFu);
        draw_wiz_text(UI_FONT_BODY, rx, PANEL_Y + 90.0f, rw, T->rightSub, L(S_OPT_GUIDE_MENU_DESC));
        Ui_DrawText(UI_FONT_TITLE, rx, PANEL_Y + 250.0f, gOn ? XCOL_LIME : T->rightSub, gOn ? L(S_OPT_YES) : L(S_OPT_NO));
    } else if (cur == OI_SHORTCUTS) {
        Ui_DrawText(UI_FONT_TITLE, rx, PANEL_Y + 34.0f, T->rightText, L(S_OPT_SHORTCUTS));
        Ui_FillRect(rx, PANEL_Y + 72.0f, rw, 1.0f, 0x44FFFFFFu);
        Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 90.0f, T->rightText, L(S_OPT_SC_INTRO));
        Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 132.0f, T->rightSub, L(S_OPT_SC_BODY));
    } else if (cur == OI_ABOUT) {
        Ui_DrawText(UI_FONT_TITLE, rx, PANEL_Y + 28.0f, T->rightText, L(S_OPT_ABOUT));
        Ui_FillRect(rx, PANEL_Y + 66.0f, rw, 1.0f, 0x44FFFFFFu);
        /* Creator card, gamercard style: photo tile (native 80 px), name and role */
        Ui_DrawColorPhoto(rx, PANEL_Y + 82.0f, 80.0f, 0xFFFFFFFFu);
        Ui_DrawBorder(rx, PANEL_Y + 82.0f, 80.0f, 80.0f, 1.0f, 0x88FFFFFFu);
        Ui_DrawText(UI_FONT_BODY, rx + 96.0f, PANEL_Y + 84.0f, T->rightText, "Juan Sebastian\nRodríguez Casas");
        Ui_DrawText(UI_FONT_CAPTION, rx + 96.0f, PANEL_Y + 134.0f, T->rightSub, L(S_ABOUT_ROLE));
        Ui_DrawText(UI_FONT_CAPTION, rx, PANEL_Y + 178.0f, T->rightText, L(S_QR_HINT));
        /* QR (148 px, 4 px modules incl. quiet zone) at native size, right of the author text: white square, dark modules */
        Ui_FillRect(rx + rw - 148.0f, PANEL_Y + 74.0f, 148.0f, 148.0f, 0xFFFFFFFFu);
        Ui_DrawIconRect(UI_ICON_QR_GITHUB, rx + rw - 148.0f, PANEL_Y + 74.0f, 148.0f, 148.0f, 0xFF000000u);
        Ui_FillRect(rx, PANEL_Y + 236.0f, rw, 1.0f, 0x33FFFFFFu);
        Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 246.0f, T->rightText, L(S_CREDITS_TITLE));
        Ui_DrawText(UI_FONT_CAPTION, rx, PANEL_Y + 274.0f, T->rightSub, L(S_CREDITS_LIST));
        Ui_DrawTextF(UI_FONT_CAPTION, rx, PANEL_Y + 430.0f, T->rightSub, L(S_ABOUT_ADAPTER_FMT),
                     (g_ipc.loaded && g_status.dongleReady) ? L(S_CONNECTED) : L(S_NOT_DETECTED),
                     (unsigned long)g_status.pairedCount);
    } else if (cur == OI_UPD) {
        UPD_STATE us = Upd_GetState();
        Ui_DrawText(UI_FONT_TITLE, rx, PANEL_Y + 34.0f, T->rightText, L(S_OPT_UPD));
        Ui_FillRect(rx, PANEL_Y + 72.0f, rw, 1.0f, 0x44FFFFFFu);
        Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 90.0f, T->rightSub, L(S_OPT_UPD_DESC));
        Ui_DrawText(UI_FONT_CAPTION, rx, PANEL_Y + 186.0f, T->rightSub, L(S_ABOUT_LINE));
        if (us == UPD_CHECKING) {
            Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 230.0f, XCOL_LIME, L(S_UPD_CHECKING));
        } else if (g_updManual && us == UPD_UP_TO_DATE) {
            Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 230.0f, XCOL_LIME, L(S_UPD_LATEST));
        } else if (g_updManual && us == UPD_CHECK_FAILED) {
            Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 230.0f, XCOL_RED, L(S_UPD_NOCONN));
            Ui_DrawText(UI_FONT_CAPTION, rx, PANEL_Y + 258.0f, T->rightSub, Upd_Error());
        }
    } else if (cur == OI_LOG) {
        Ui_DrawText(UI_FONT_TITLE, rx, PANEL_Y + 34.0f, T->rightText, L(S_OPT_LOG));
        Ui_FillRect(rx, PANEL_Y + 72.0f, rw, 1.0f, 0x44FFFFFFu);
        Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 90.0f, T->rightSub, L(S_OPT_LOG_DESC));
    } else if (cur == OI_REPORT) {
        Ui_DrawText(UI_FONT_TITLE, rx, PANEL_Y + 34.0f, T->rightText, L(S_OPT_REPORT));
        Ui_FillRect(rx, PANEL_Y + 72.0f, rw, 1.0f, 0x44FFFFFFu);
        Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 90.0f, T->rightSub, L(S_OPT_REPORT_DESC));
    } else if (cur == OI_GUIDE) {
        Ui_DrawText(UI_FONT_TITLE, rx, PANEL_Y + 34.0f, T->rightText, L(S_WIZ_GUIDE));
        Ui_FillRect(rx, PANEL_Y + 72.0f, rw, 1.0f, 0x44FFFFFFu);
        draw_wiz_text(UI_FONT_BODY, rx, PANEL_Y + 90.0f, rw, T->rightSub, L(S_OPT_GUIDE_DESC));
    } else if (cur == OI_PADCAP) {
        Ui_DrawText(UI_FONT_TITLE, rx, PANEL_Y + 34.0f, T->rightText, L(S_SNAP_SHORT));
        Ui_FillRect(rx, PANEL_Y + 72.0f, rw, 1.0f, 0x44FFFFFFu);
        Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 90.0f, T->rightSub, L(S_OPT_PADCAP_DESC));
    } else {
        Ui_DrawText(UI_FONT_TITLE, rx, PANEL_Y + 34.0f, T->rightText, L(S_OPT_QUIT));
        Ui_FillRect(rx, PANEL_Y + 72.0f, rw, 1.0f, 0x44FFFFFFu);
        Ui_DrawText(UI_FONT_BODY, rx, PANEL_Y + 90.0f, T->rightSub, L(S_OPT_QUIT_DESC));
    }

    leg[0].kind = LEG_A; leg[0].key = "A"; leg[0].label = L(S_SELECT);
    leg[1].kind = LEG_B; leg[1].key = "B"; leg[1].label = L(S_BACK);
    draw_legend(leg, 2);
}

/* --- D-Pad + Left Stick hold-repeat navigation --- */
static WORD compute_nav_repeat(const XINPUT_GAMEPAD* gp) {
    DWORD now = GetTickCount();
    WORD curDir = (WORD)(gp->wButtons & (XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN |
                                         XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT));
    WORD edge;
    WORD out = 0u;

    if (gp->sThumbLY >  18000) curDir |= XINPUT_GAMEPAD_DPAD_UP;
    if (gp->sThumbLY < -18000) curDir |= XINPUT_GAMEPAD_DPAD_DOWN;
    if (gp->sThumbLX < -18000) curDir |= XINPUT_GAMEPAD_DPAD_LEFT;
    if (gp->sThumbLX >  18000) curDir |= XINPUT_GAMEPAD_DPAD_RIGHT;

    edge = (WORD)(curDir & (~g_prevLogicDir));
    g_prevLogicDir = curDir;

    if (edge != 0u) {
        g_holdDir = edge;
        g_holdNextTick = now + 380u;
        out |= edge;
    } else if (curDir == 0u) {
        g_holdDir = 0u;
    } else if ((curDir & g_holdDir) != 0u && now >= g_holdNextTick) {
        g_holdNextTick = now + 90u;
        out |= (WORD)(curDir & g_holdDir);
    }
    return out;
}

static VOID go_screen(BT360_SCREEN next, BOOL forward) {
    g_screen    = next;
    g_slideAnim = forward ? 36.0f : -36.0f;
    play_sfx(forward ? SFX_PIVOT : SFX_BACK);
    if (next == SCREEN_TESTER) {
        g_remapPort = g_inputPort; /* test the controller that pressed "Probar", native or Bluetooth */
        reload_edit_profile();
    } else if (next == SCREEN_REMAP) {
        if (!g_ports[g_remapPort].active) {
            int i;
            for (i = 0; i < 4; i++) {
                if (g_ports[i].active) {
                    g_remapPort = i;
                    break;
                }
            }
        }
        reload_edit_profile();
    }
}

/* --- Input handling --- */
static BOOL handle_input(const XINPUT_GAMEPAD* gp, const XINPUT_GAMEPAD* prev) {
    WORD pressed = (WORD)(gp->wButtons & (~prev->wButtons));
    WORD nav;

    /* Isolated Exclusive Controller Tester: hold B for 1.5 seconds to exit! */
    if (g_screen == SCREEN_TESTER) {
        if ((gp->wButtons & XINPUT_GAMEPAD_B) != 0u) {
            DWORD now = GetTickCount();
            if (g_testerHoldBStart == 0u) {
                g_testerHoldBStart = now;
            } else if ((now - g_testerHoldBStart) >= 1500u) {
                g_testerHoldBStart  = 0u;
                g_blockBAfterTester = TRUE;
                go_screen(SCREEN_ROOT, FALSE);
            }
        } else {
            g_testerHoldBStart = 0u;
        }
        return TRUE;
    }

    if (g_blockBAfterTester) {
        if ((gp->wButtons & XINPUT_GAMEPAD_B) == 0u) {
            g_blockBAfterTester = FALSE;
        } else {
            pressed &= (WORD)(~XINPUT_GAMEPAD_B);
        }
    }

    /* A new mapping changes what a button still held down reports: with the Nintendo preset the X that applied it
     * turns into Y, which resets the profile again. Start over once everything is released. */
    if (g_remapWaitRelease) {
        if (gp->wButtons != 0u || gp->bLeftTrigger > 60u || gp->bRightTrigger > 60u) return TRUE;
        g_remapWaitRelease = FALSE;
    }

    /* Step-by-step Button Mapping Wizard (for generic controllers) */
    if (g_wizardActive) {
        DWORD now = GetTickCount();
        if (pressed & XINPUT_GAMEPAD_BACK) {
            g_wizardActive = FALSE;
            if (g_ipc.SetRemapBypass) g_ipc.SetRemapBypass(FALSE);
            play_sfx(SFX_BACK);
            set_toast(L(S_T_WIZ_CANCEL));
            return TRUE;
        }
        if (now < g_wizardReadyAt) {
            g_captureBase = g_liveRaw;
            return TRUE;
        }
        if (pressed & XINPUT_GAMEPAD_START) {
            g_wizardStep++;
            g_wizardReadyAt = now + 260u;
            g_captureBase   = g_liveRaw;
            play_sfx(SFX_FOCUS);
        } else if (g_liveValid) {
            int phys = detect_pressed_input(&g_liveRaw, &g_captureBase);
            if (phys >= 0) {
                g_editProf.btnMap[g_wizardOrder[g_wizardStep]] = (uint8_t)phys;
                g_wizardStep++;
                g_wizardReadyAt = now + 280u;
                g_captureBase   = g_liveRaw;
                play_sfx(SFX_CONFIRM);
            }
        }
        if (g_wizardStep >= WIZARD_STEPS) {
            g_wizardActive = FALSE;
            if (g_ipc.SetRemapBypass) g_ipc.SetRemapBypass(FALSE);
            if (g_ports[g_remapPort].active && g_ipc.SetRemapProfile) {
                g_editProf.inUse = 1u;
                g_editProf.isUsb = g_ports[g_remapPort].isUsb;
                memcpy(g_editProf.deviceId, g_ports[g_remapPort].deviceId, 6u);
                g_ipc.SetRemapProfile(&g_editProf);
                g_remapWaitRelease = TRUE;
            }
            play_sfx(SFX_CONFIRM);
            set_toast(L(S_T_WIZ_DONE));
        }
        return TRUE;
    }

    /* Interactive single-button remap capture mode */
    if (g_capturing) {
        if ((GetTickCount() - g_captureStart) >= 5000u) {
            g_capturing = FALSE;
            if (g_ipc.SetRemapBypass) g_ipc.SetRemapBypass(FALSE);
            play_sfx(SFX_BACK);
            set_toast(L(S_T_CAP_CANCEL));
            return TRUE;
        }
        if (g_liveValid) {
            int phys = detect_pressed_input(&g_liveRaw, &g_captureBase);
            if (phys >= 0 && g_remapRow < (int)BT360_REMAP_INPUT_COUNT) {
                g_editProf.btnMap[g_remapRow] = (uint8_t)phys;
                g_capturing = FALSE;
                if (g_ipc.SetRemapBypass) g_ipc.SetRemapBypass(FALSE);
                g_remapWaitRelease = TRUE;
                play_sfx(SFX_CONFIRM);
                set_toast(L(S_T_CAPTURED));
            }
        }
        return TRUE;
    }

    nav = compute_nav_repeat(gp);

    /* Music folder browser modal */
    if (g_dirOpen) {
        dir_handle_input(pressed, nav);
        return TRUE;
    }

    /* Confirm Exit Modal */
    if (g_confirmExit) {
        if (pressed & XINPUT_GAMEPAD_A) return FALSE;
        if (pressed & XINPUT_GAMEPAD_B) {
            g_confirmExit = FALSE;
            play_sfx(SFX_BACK);
        }
        return TRUE;
    }

    /* Confirm Forget Modal */
    if (g_confirmForget) {
        if (pressed & XINPUT_GAMEPAD_A) {
            if (g_btListCount > 0u && g_btSel < (int)g_btListCount && g_ipc.ForgetDevice) {
                g_ipc.ForgetDevice(g_btList[g_btSel].bdAddr);
                if (memcmp(g_btList[g_btSel].bdAddr, g_prefAudio, 6u) == 0) {
                    memset(g_prefAudio, 0, 6u); /* forgotten headset can no longer be the preferred one */
                    settings_save();
                }
                play_sfx(SFX_CONFIRM);
                set_toast(L(S_T_FORGOTTEN));
            }
            g_confirmForget = FALSE;
        } else if (pressed & XINPUT_GAMEPAD_B) {
            g_confirmForget = FALSE;
            play_sfx(SFX_BACK);
        }
        return TRUE;
    }

    /* --- SCREEN_ROOT --- */
    if (g_screen == SCREEN_ROOT) {
        if (nav & XINPUT_GAMEPAD_DPAD_UP)   { g_rootSel = (g_rootSel + ROOT_ROWS - 1) % ROOT_ROWS; play_sfx(SFX_FOCUS); }
        if (nav & XINPUT_GAMEPAD_DPAD_DOWN) { g_rootSel = (g_rootSel + 1) % ROOT_ROWS; play_sfx(SFX_FOCUS); }

        if (pressed & XINPUT_GAMEPAD_A) {
            if (g_rootSel == 0)      go_screen(SCREEN_DEVICES, TRUE);
            else if (g_rootSel == 1) go_screen(SCREEN_AUDIO, TRUE);
            else if (g_rootSel == 2) go_screen(SCREEN_MUSIC, TRUE);
            else if (g_rootSel == 3) go_screen(SCREEN_PADS, TRUE);
            else if (g_rootSel == 4) go_screen(SCREEN_REMAP, TRUE);
            else if (g_rootSel == 5) {
                g_testerHoldBStart = 0u;
                go_screen(SCREEN_TESTER, TRUE);
            } else {
                /* Help and Options share the Options screen code: a different item list */
                g_optGroup = (g_rootSel == 6) ? OI_G_HELP : -1;
                g_optSel   = 0;
                go_screen(SCREEN_OPTIONS, TRUE);
            }
        } else if (pressed & XINPUT_GAMEPAD_B) {
            g_confirmExit = TRUE;
            play_sfx(SFX_FOCUS);
        }
        return TRUE;
    }

    /* Back button returns cleanly to Root on all sub-screens */
    if (pressed & XINPUT_GAMEPAD_B) {
        go_screen(SCREEN_ROOT, FALSE);
        return TRUE;
    }

    /* --- SCREEN_OPTIONS --- */
    if (g_screen == SCREEN_OPTIONS) {
        int  n, cur = opt_current();
        BOOL change = ((pressed & XINPUT_GAMEPAD_A) || (nav & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT)));
        opt_list(&n);
        if (nav & XINPUT_GAMEPAD_DPAD_UP)   { g_optSel = (g_optSel + n - 1) % n; play_sfx(SFX_FOCUS); }
        if (nav & XINPUT_GAMEPAD_DPAD_DOWN) { g_optSel = (g_optSel + 1) % n; play_sfx(SFX_FOCUS); }

        if (cur == OI_PADCAP && (pressed & XINPUT_GAMEPAD_A)) {
            /* One obvious controller (the generic one, or the only one): straight to the wizard; else pick it */
            int i, active = 0, first = -1, port = generic_pad_port();
            for (i = 0; i < 4; i++) {
                if (g_ports[i].active) { active++; if (first < 0) first = i; }
            }
            if (port < 0 && active == 1) port = first;
            if (g_ipc.GetRawCapture == NULL || active == 0) {
                play_sfx(SFX_ERROR);
                set_toast(active == 0 ? L(S_NO_PAD_PORT) : L(S_SNAP_RESTART));
            } else if (port >= 0) {
                pc_start(port);
                play_sfx(SFX_CONFIRM);
            } else {
                g_padSel = first;
                go_screen(SCREEN_PADS, TRUE);
                set_toast(L(S_PADCAP_PICK));
            }
        } else if (cur == OI_SFX && change) {
            g_sfxEnabled = g_sfxEnabled ? FALSE : TRUE;
            settings_save();
            play_sfx(SFX_CONFIRM);
            set_toast(g_sfxEnabled ? L(S_T_SFX_ON) : L(S_T_SFX_OFF));
        } else if (cur == OI_LANG && change) {
            /* Cycle Automático -> Español -> English -> Português, saved immediately */
            g_langSetting = (nav & XINPUT_GAMEPAD_DPAD_LEFT) ? ((g_langSetting + 3) % 4) : ((g_langSetting + 1) % 4);
            lang_apply();
            settings_save();
            play_sfx(SFX_CONFIRM);
        } else if (cur == OI_PREF_AUDIO && change) {
            pref_audio_cycle((nav & XINPUT_GAMEPAD_DPAD_LEFT) ? -1 : 1);
            settings_save();
            play_sfx(SFX_CONFIRM);
        } else if (cur == OI_AUTORC && change) {
            g_audioAutoReconnect = g_audioAutoReconnect ? FALSE : TRUE;
            settings_save();
            play_sfx(SFX_CONFIRM);
        } else if (cur == OI_GUIDE_MENU && change) {
            guide_menu_set(guide_menu_enabled() ? FALSE : TRUE);
            play_sfx(SFX_CONFIRM);
        } else if (cur == OI_UPD && (pressed & XINPUT_GAMEPAD_A)) {
            g_updManual    = TRUE;
            g_updDismissed = FALSE; /* a manual check always shows the update dialog */
            Upd_StartCheck();
            play_sfx(SFX_CONFIRM);
        } else if (cur == OI_LOG && (pressed & XINPUT_GAMEPAD_A)) {
            log_copy_start();
            play_sfx(SFX_CONFIRM);
        } else if (cur == OI_REPORT && (pressed & XINPUT_GAMEPAD_A)) {
            report_open();
            play_sfx(SFX_CONFIRM);
        } else if (cur == OI_GUIDE && (pressed & XINPUT_GAMEPAD_A)) {
            wiz_goto(WIZ_WELCOME);
            play_sfx(SFX_CONFIRM);
        } else if (cur == OI_QUIT && (pressed & XINPUT_GAMEPAD_A)) {
            return FALSE;
        }
        return TRUE;
    }

    if (!g_ipc.loaded) return TRUE;

    /* --- SCREEN_DEVICES --- */
    if (g_screen == SCREEN_DEVICES) {
        if (g_btListCount > 0u) {
            if (nav & XINPUT_GAMEPAD_DPAD_UP) {
                g_btSel = (g_btSel > 0) ? (g_btSel - 1) : ((int)g_btListCount - 1);
                play_sfx(SFX_FOCUS);
            }
            if (nav & XINPUT_GAMEPAD_DPAD_DOWN) {
                g_btSel = (g_btSel + 1) % (int)g_btListCount;
                play_sfx(SFX_FOCUS);
            }
            if (g_btSel < g_btScroll) g_btScroll = g_btSel;
            if (g_btSel >= g_btScroll + DEV_VIS) g_btScroll = g_btSel - (DEV_VIS - 1);
        }
        if (pressed & XINPUT_GAMEPAD_X) {
            if (g_status.scanning && g_ipc.StopScan) {
                g_ipc.StopScan();
                play_sfx(SFX_BACK);
                set_toast(L(S_T_SCAN_STOP));
            } else if (g_ipc.StartScan) {
                g_ipc.StartScan(35u);
                play_sfx(SFX_CONFIRM);
                set_toast(L(S_T_SCAN_START));
            }
        }
        if (g_btListCount > 0u && g_btSel < (int)g_btListCount) {
            const BT360_IPC_DEVICE* d = &g_btList[g_btSel];
            if (pressed & XINPUT_GAMEPAD_A) {
                if (d->isConnected) {
                    play_sfx(SFX_BACK);
                    if (d->deviceClass == BT360_DEV_CLASS_AUDIO && g_ipc.DisconnectAudio) {
                        g_ipc.DisconnectAudio();
                        set_toast(L(S_T_AUDIO_OFF));
                    } else if (g_ipc.DisconnectDevice) {
                        g_ipc.DisconnectDevice(d->bdAddr);
                        set_toast(L(S_T_DEV_OFF));
                    }
                } else {
                    play_sfx(SFX_CONFIRM);
                    if (d->deviceClass == BT360_DEV_CLASS_AUDIO && g_ipc.ConnectAudio) {
                        conn_begin(d->bdAddr, TRUE, TRUE);
                        g_ipc.ConnectAudio(d->bdAddr);
                        set_toast(L(S_T_CONN_AUDIO));
                    } else if (g_ipc.ConnectDevice) {
                        conn_begin(d->bdAddr, FALSE, TRUE);
                        g_ipc.ConnectDevice(d->bdAddr, d->addrType);
                        set_toast(L(S_T_CONN_PAD));
                    }
                }
            } else if (pressed & XINPUT_GAMEPAD_Y) {
                g_confirmForget = TRUE;
                play_sfx(SFX_FOCUS);
            }
        }
    }
    /* --- SCREEN_AUDIO --- */
    else if (g_screen == SCREEN_AUDIO) {
        if (nav & XINPUT_GAMEPAD_DPAD_UP)   { g_audioSel = (g_audioSel + 4) % 5; play_sfx(SFX_FOCUS); }
        if (nav & XINPUT_GAMEPAD_DPAD_DOWN) { g_audioSel = (g_audioSel + 1) % 5; play_sfx(SFX_FOCUS); }

        if (g_audioSel == 0 && g_ipc.SetVolume) {
            DWORD v = g_audioStatus.volume;
            if (nav & XINPUT_GAMEPAD_DPAD_LEFT) {
                v = (v >= 5u) ? (v - 5u) : 0u;
                g_ipc.SetVolume(v);
            } else if (nav & XINPUT_GAMEPAD_DPAD_RIGHT) {
                v = (v <= 95u) ? (v + 5u) : 100u;
                g_ipc.SetVolume(v);
            }
        } else if (g_audioSel == 1 && (pressed & XINPUT_GAMEPAD_A) && g_ipc.SetMute) {
            g_ipc.SetMute(g_audioStatus.muted ? FALSE : TRUE);
            play_sfx(SFX_CONFIRM);
        } else if (g_audioSel == 2 && (pressed & XINPUT_GAMEPAD_A) && g_ipc.SetAudioCapture) {
            g_ipc.SetAudioCapture(g_audioStatus.captureEnabled ? FALSE : TRUE);
            play_sfx(SFX_CONFIRM);
        } else if (g_audioSel == 3 && (pressed & XINPUT_GAMEPAD_A) && g_ipc.PlayTestTone) {
            g_ipc.PlayTestTone();
            play_sfx(SFX_CONFIRM);
            set_toast(L(S_T_MELODY));
        } else if (g_audioSel == 4 && (pressed & XINPUT_GAMEPAD_A) && g_ipc.DisconnectAudio) {
            g_ipc.DisconnectAudio();
            play_sfx(SFX_BACK);
            set_toast(L(S_T_AUDIO_OFF));
        }
    }
    /* --- SCREEN_MUSIC --- */
    else if (g_screen == SCREEN_MUSIC) {
        WORD keys = (WORD)((pressed & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_Y |
                                       XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER)) |
                           (nav & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT |
                                   XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN)));
        if (pressed & XINPUT_GAMEPAD_X) {
            play_sfx(SFX_CONFIRM);
            music_folder_edit();
        } else if (keys != 0u && g_ipc.MusicCommand == NULL) {
            set_toast(L(S_T_MUSIC_OLD));
        } else if (keys != 0u) {
            DWORD cmd;
            if (keys & XINPUT_GAMEPAD_A) {
                cmd = (g_music.state == BT360_MUSIC_STATE_STOPPED) ? BT360_MUSIC_PLAY : BT360_MUSIC_PAUSE;
            } else if (keys & XINPUT_GAMEPAD_Y)              { cmd = BT360_MUSIC_SHUFFLE;
            } else if (keys & XINPUT_GAMEPAD_LEFT_SHOULDER)  { cmd = BT360_MUSIC_PREV;
            } else if (keys & XINPUT_GAMEPAD_RIGHT_SHOULDER) { cmd = BT360_MUSIC_NEXT;
            } else if (keys & XINPUT_GAMEPAD_DPAD_UP)        { cmd = BT360_MUSIC_GAME_VOL_UP;
            } else if (keys & XINPUT_GAMEPAD_DPAD_DOWN)      { cmd = BT360_MUSIC_GAME_VOL_DOWN;
            } else {
                cmd = (keys & XINPUT_GAMEPAD_DPAD_RIGHT) ? BT360_MUSIC_VOL_UP : BT360_MUSIC_VOL_DOWN;
            }
            g_ipc.MusicCommand(cmd);
            play_sfx((cmd >= BT360_MUSIC_VOL_UP) ? SFX_FOCUS : SFX_CONFIRM);
            if (cmd == BT360_MUSIC_PLAY) set_toast(L(S_T_MUSIC_PLAY));
        }
    }
    /* --- SCREEN_PADS --- */
    else if (g_screen == SCREEN_PADS) {
        if (nav & XINPUT_GAMEPAD_DPAD_UP)   { g_padSel = (g_padSel + 3) % 4; play_sfx(SFX_FOCUS); }
        if (nav & XINPUT_GAMEPAD_DPAD_DOWN) { g_padSel = (g_padSel + 1) % 4; play_sfx(SFX_FOCUS); }

        if (pressed & XINPUT_GAMEPAD_A) {
            if (g_ports[g_padSel].active && g_ipc.TestRumble) {
                g_ipc.TestRumble((DWORD)g_padSel, 220u, 220u, 600u);
                play_sfx(SFX_CONFIRM);
                set_toast(L(S_T_RUMBLE));
            } else {
                play_sfx(SFX_ERROR);
                set_toast(L(S_NO_PAD_PORT));
            }
        } else if (pressed & XINPUT_GAMEPAD_X) {
            g_remapPort = g_padSel;
            g_testerHoldBStart = 0u;
            go_screen(SCREEN_TESTER, TRUE);
        } else if (pressed & XINPUT_GAMEPAD_Y) {
            if (g_ports[g_padSel].active && g_ipc.GetRawCapture != NULL) {
                pc_start(g_padSel);
                play_sfx(SFX_CONFIRM);
            } else {
                play_sfx(SFX_ERROR);
                set_toast(g_ports[g_padSel].active ? L(S_SNAP_RESTART) : L(S_NO_PAD_PORT));
            }
        }
    }
    /* --- SCREEN_REMAP --- */
    else if (g_screen == SCREEN_REMAP) {
        if (gp->bLeftTrigger >= 180u && prev->bLeftTrigger < 120u) {
            g_remapPort = (g_remapPort + 3) % 4;
            reload_edit_profile();
            play_sfx(SFX_FOCUS);
        }
        if (gp->bRightTrigger >= 180u && prev->bRightTrigger < 120u) {
            g_remapPort = (g_remapPort + 1) % 4;
            reload_edit_profile();
            play_sfx(SFX_FOCUS);
        }
        if (nav & XINPUT_GAMEPAD_DPAD_UP) {
            g_remapRow = (g_remapRow > 0) ? (g_remapRow - 1) : (REMAP_TOTAL_ROWS - 1);
            play_sfx(SFX_FOCUS);
        }
        if (nav & XINPUT_GAMEPAD_DPAD_DOWN) {
            g_remapRow = (g_remapRow + 1) % REMAP_TOTAL_ROWS;
            play_sfx(SFX_FOCUS);
        }
        if (g_remapRow < g_remapScroll) g_remapScroll = g_remapRow;
        if (g_remapRow >= g_remapScroll + 9) g_remapScroll = g_remapRow - 8;

        if (g_remapRow < (int)BT360_REMAP_INPUT_COUNT) {
            if (nav & XINPUT_GAMEPAD_DPAD_LEFT) {
                uint8_t cur = g_editProf.btnMap[g_remapRow];
                if (cur == 0u) cur = BT360_IN_NONE;
                else if (cur == BT360_IN_NONE) cur = (uint8_t)(BT360_REMAP_INPUT_COUNT - 1u);
                else cur--;
                g_editProf.btnMap[g_remapRow] = cur;
                play_sfx(SFX_FOCUS);
            } else if (nav & XINPUT_GAMEPAD_DPAD_RIGHT) {
                uint8_t cur = g_editProf.btnMap[g_remapRow];
                if (cur == BT360_IN_NONE) cur = 0u;
                else if (cur >= (uint8_t)(BT360_REMAP_INPUT_COUNT - 1u)) cur = BT360_IN_NONE;
                else cur++;
                g_editProf.btnMap[g_remapRow] = cur;
                play_sfx(SFX_FOCUS);
            } else if (pressed & XINPUT_GAMEPAD_A) {
                if (g_ipc.SetRemapBypass) g_ipc.SetRemapBypass(TRUE);
                g_captureBase  = g_liveRaw;
                g_captureStart = GetTickCount();
                g_capturing    = TRUE;
                play_sfx(SFX_CONFIRM);
            }
        } else if (g_remapRow == 17) {
            if (nav & XINPUT_GAMEPAD_DPAD_LEFT) {
                g_editProf.deadzonePct = (g_editProf.deadzonePct >= 5u) ? (uint8_t)(g_editProf.deadzonePct - 5u) : 0u;
                play_sfx(SFX_FOCUS);
            } else if (nav & XINPUT_GAMEPAD_DPAD_RIGHT) {
                g_editProf.deadzonePct = (g_editProf.deadzonePct <= 25u) ? (uint8_t)(g_editProf.deadzonePct + 5u) : 30u;
                play_sfx(SFX_FOCUS);
            }
        } else {
            uint8_t bit = (uint8_t)(1u << (g_remapRow - 18));
            if ((pressed & XINPUT_GAMEPAD_A) || (nav & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT))) {
                g_editProf.flags ^= bit;
                play_sfx(SFX_CONFIRM);
            }
        }

        if (pressed & XINPUT_GAMEPAD_LEFT_SHOULDER) {
            if (g_ports[g_remapPort].active) {
                if (g_ipc.SetRemapBypass) g_ipc.SetRemapBypass(TRUE);
                g_wizardActive  = TRUE;
                g_wizardStep    = 0;
                g_wizardReadyAt = GetTickCount() + 300u;
                g_captureBase   = g_liveRaw;
                play_sfx(SFX_CONFIRM);
            } else {
                play_sfx(SFX_ERROR);
                set_toast(L(S_T_CONNECT_FIRST));
            }
            return TRUE;
        }
        if (pressed & XINPUT_GAMEPAD_X) {
            if (g_ports[g_remapPort].active && g_ipc.ApplyRemapPreset) {
                g_remapPreset = (g_remapPreset + 1) % 3;
                g_ipc.ApplyRemapPreset(g_ports[g_remapPort].deviceId, g_ports[g_remapPort].isUsb, (DWORD)g_remapPreset);
                g_remapWaitRelease = TRUE;
                reload_edit_profile();
                play_sfx(SFX_CONFIRM);
                set_toast(L(S_T_PRESET));
            } else {
                play_sfx(SFX_ERROR);
                set_toast(L(S_T_NEED_PAD));
            }
        }
        if (pressed & XINPUT_GAMEPAD_START) {
            if (g_ports[g_remapPort].active && g_ipc.SetRemapProfile) {
                g_editProf.inUse = 1u;
                g_editProf.isUsb = g_ports[g_remapPort].isUsb;
                memcpy(g_editProf.deviceId, g_ports[g_remapPort].deviceId, 6u);
                g_ipc.SetRemapProfile(&g_editProf);
                g_remapWaitRelease = TRUE;
                play_sfx(SFX_CONFIRM);
                set_toast(L(S_T_SAVED));
            } else {
                play_sfx(SFX_ERROR);
                set_toast(L(S_T_NEED_PAD));
            }
        }
        if (pressed & XINPUT_GAMEPAD_Y) {
            if (g_ports[g_remapPort].active && g_ipc.ResetRemapProfile) {
                g_ipc.ResetRemapProfile(g_ports[g_remapPort].deviceId);
                g_remapWaitRelease = TRUE;
                reload_edit_profile();
                play_sfx(SFX_BACK);
                set_toast(L(S_T_RESET));
            } else {
                play_sfx(SFX_ERROR);
                set_toast(L(S_T_NEED_PAD));
            }
        }
    }

    return TRUE;
}

void __cdecl main(void) {
    XINPUT_STATE   st;
    XINPUT_GAMEPAD prevGp;
    DWORD          lastPollTick = 0;
    BOOL           running = TRUE;

    memset(&prevGp, 0, sizeof(prevGp));
    memset(&g_status, 0, sizeof(g_status));
    memset(g_ports, 0, sizeof(g_ports));
    memset(&g_audioStatus, 0, sizeof(g_audioStatus));
    memset(g_toastMsg, 0, sizeof(g_toastMsg));

    if (!Ui_Init()) {
        return;
    }

    UiSfx_Init();
    mount_hdd1();
    settings_load();
    music_folder_load();
    lang_apply();
    settings_save(); /* publish the resolved language (byte 2) for bt360.xex */
    resolve_ipc();
    aurora_art_install();
    wiz_start_at_launch();
    /* "Blue360 Player" in the Guide's Multimedia tab leaves this flag: open on Music */
    if (DeleteFileA("Hdd1:\\bt360_abrir_musica.flag") && g_wiz == WIZ_NONE) {
        g_rootSel = 2;
        g_screen  = SCREEN_MUSIC;
    }
    poll_ipc_data();
    reload_edit_profile();
    Upd_StartCheck();

    while (running) {
        DWORD now = GetTickCount();
        DWORD u;
        XINPUT_GAMEPAD curGp;
        BOOL anyPad = FALSE;
        memset(&curGp, 0, sizeof(curGp));

        {
            BOOL gotInput = FALSE;
            for (u = 0; u < 4u; u++) {
                memset(&st, 0, sizeof(st));
                memset(&g_portGp[u], 0, sizeof(g_portGp[u]));
                g_portOn[u] = (XInputGetState(u, &st) == ERROR_SUCCESS);
                if (!g_portOn[u]) continue;
                g_portGp[u] = st.Gamepad;
                if (!anyPad) {
                    curGp = st.Gamepad;
                    anyPad = TRUE;
                }
                if (!gotInput && (st.Gamepad.wButtons != 0u ||
                    st.Gamepad.bLeftTrigger > 60u || st.Gamepad.bRightTrigger > 60u ||
                    st.Gamepad.sThumbLX > 12000 || st.Gamepad.sThumbLX < -12000 ||
                    st.Gamepad.sThumbLY > 12000 || st.Gamepad.sThumbLY < -12000 ||
                    st.Gamepad.sThumbRX > 12000 || st.Gamepad.sThumbRX < -12000 ||
                    st.Gamepad.sThumbRY > 12000 || st.Gamepad.sThumbRY < -12000)) {
                    curGp = st.Gamepad;
                    gotInput = TRUE;
                    g_inputPort = (int)u;
                }
            }
        }

        /* Tester follows whichever controller is being used */
        if (g_screen == SCREEN_TESTER && g_inputPort != g_remapPort) {
            g_remapPort = g_inputPort;
            reload_edit_profile();
        }

        if (g_ipc.loaded && g_ipc.GetRawPortState && g_ports[g_remapPort].active) {
            g_liveValid = g_ipc.GetRawPortState((DWORD)g_remapPort, &g_liveRaw, &g_liveMapped);
        } else if (g_screen == SCREEN_TESTER) {
            g_liveRaw    = g_portGp[g_remapPort]; /* native controller on that port */
            g_liveMapped = g_liveRaw;
            g_liveValid  = anyPad;
        } else {
            g_liveRaw    = curGp;
            g_liveMapped = curGp;
            g_liveValid  = anyPad;
        }

        if (now - lastPollTick >= 150u) {
            lastPollTick = now;
            poll_ipc_data();
            if (g_ipc.loaded) conn_update();
        }

        /* Screenshot: click both sticks (L3 + R3), saved as Hdd1:\blue360_NN.bmp; sound only so the shot stays clean */
        {
            const WORD shot = (WORD)(XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB);
            if ((curGp.wButtons & shot) == shot && (prevGp.wButtons & shot) != shot) {
                static int shotIdx = 1;
                char path[40];
                FILE* probe;
                for (; shotIdx < 100; shotIdx++) {
                    _snprintf_s(path, sizeof(path), _TRUNCATE, "Hdd1:\\blue360_%02d.bmp", shotIdx);
                    probe = fopen(path, "rb");
                    if (probe == NULL) break;
                    fclose(probe);
                }
                if (shotIdx < 100) {
                    Ui_RequestScreenshot(path);
                    shotIdx++;
                    play_sfx(SFX_CONFIRM);
                }
            }
        }

        padcap_tick();
        if (g_logCopy == 1) { /* copying: ignore input so the app can't exit mid-write */ }
        else if (g_repUi != 0) report_modal_input(&curGp, &prevGp);
        else if (g_pc != PC_NONE) padcap_input(&curGp, &prevGp);
        else if (g_wiz != WIZ_NONE) wizard_input(&curGp, &prevGp);
        else if (g_instUi != INSTUI_NONE) install_modal_input(&curGp, &prevGp);
        else if (update_modal_active()) update_modal_input(&curGp, &prevGp);
        else running = handle_input(&curGp, &prevGp);
        prevGp = curGp;
        g_frameNum++;

        if (g_logCopy >= 2) { /* background USB copy finished */
            BOOL ok = (g_logCopy == 2);
            InterlockedExchange(&g_logCopy, 0);
            play_sfx(ok ? SFX_CONFIRM : SFX_ERROR);
            set_toast(ok ? L(S_T_LOG_OK) : L(S_T_LOG_FAIL));
        }

        g_slideAnim *= 0.72f;
        if (g_slideAnim > -0.4f && g_slideAnim < 0.4f) g_slideAnim = 0.0f;
        g_volAnim += ((float)g_audioStatus.volume - g_volAnim) * 0.28f;

        Ui_BeginFrame(T->bgBot);
        if (g_wiz != WIZ_NONE)               draw_wizard(); /* its own screen, nothing behind it */
        else if (g_screen == SCREEN_ROOT)    draw_screen_root();
        else if (g_screen == SCREEN_DEVICES) draw_screen_devices();
        else if (g_screen == SCREEN_AUDIO)   draw_screen_audio();
        else if (g_screen == SCREEN_PADS)    draw_screen_pads();
        else if (g_screen == SCREEN_REMAP)   draw_screen_remap();
        else if (g_screen == SCREEN_TESTER)  draw_screen_tester();
        else if (g_screen == SCREEN_MUSIC)   draw_screen_music();
        else                                 draw_screen_options();
        if (g_repUi != 0) draw_report_modal();
        else if (g_pc != PC_NONE) draw_padcap_modal();
        else if (g_instUi != INSTUI_NONE) draw_install_modal();
        else if (g_wiz == WIZ_NONE && update_modal_active()) draw_update_modal(); /* waits for the guide */
        if (g_logCopy == 1) draw_log_copy_overlay();
        Ui_EndFrame();
    }

    if (g_ipc.loaded) {
        if (g_ipc.SetRemapBypass) {
            g_ipc.SetRemapBypass(FALSE);
        }
        if (g_ipc.SetAudioCapture && g_audioStatus.captureEnabled) {
            g_ipc.SetAudioCapture((BOOL)2);
            Sleep(30u);
        }
    }
    UiSfx_Shutdown();
    Ui_Shutdown();
    XLaunchNewImage(XLAUNCH_KEYWORD_DEFAULT_APP, 0u);
}
