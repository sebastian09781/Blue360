#ifndef BT360_IPC_H
#define BT360_IPC_H

#include <xtl.h>
#include <stdint.h>

/*
 * BT360 Resident Plugin <-> bt360_manager.xex IPC ABI (exported by ordinal 1..24)
 * bt360_manager.xex resolves these exports dynamically from XexGetModuleHandle("bt360.xex")
 * via XexGetProcedureAddress(hMod, ordinal, &fn).
 */
#define BT360_IPC_ABI_VERSION    0x00020100u
#define BT360_IPC_MAX_DEVICES    16u
#define BT360_IPC_NAME_LEN       48u
#define BT360_REMAP_MAX_PROFILES 16u
#define BT360_REMAP_INPUT_COUNT  17u

#define BT360_ADDR_CLASSIC       0u
#define BT360_ADDR_LE_PUBLIC     1u
#define BT360_ADDR_LE_RANDOM     2u

/* Device class bit in deviceClass */
#define BT360_DEV_CLASS_GAMEPAD  0u
#define BT360_DEV_CLASS_AUDIO    1u

/* Official Xbox 360 Guide bit (used in GetRawPortState wButtons for UI/capture) */
#define BT360_XINPUT_GUIDE_BIT   0x0400u

/* Remap logical input indices (0..16, or 0xFF = disabled/none) */
#define BT360_IN_DPAD_UP         0u
#define BT360_IN_DPAD_DOWN       1u
#define BT360_IN_DPAD_LEFT       2u
#define BT360_IN_DPAD_RIGHT      3u
#define BT360_IN_START           4u
#define BT360_IN_BACK            5u
#define BT360_IN_LTHUMB          6u
#define BT360_IN_RTHUMB          7u
#define BT360_IN_LB              8u
#define BT360_IN_RB              9u
#define BT360_IN_A               10u
#define BT360_IN_B               11u
#define BT360_IN_X               12u
#define BT360_IN_Y               13u
#define BT360_IN_LT              14u
#define BT360_IN_RT              15u
#define BT360_IN_GUIDE           16u
#define BT360_IN_NONE            0xFFu

/* Remap flags */
#define BT360_REMAP_FLAG_SWAP_STICKS 0x01u
#define BT360_REMAP_FLAG_INVERT_LX   0x02u
#define BT360_REMAP_FLAG_INVERT_LY   0x04u
#define BT360_REMAP_FLAG_INVERT_RX   0x08u
#define BT360_REMAP_FLAG_INVERT_RY   0x10u

/* Quick presets */
#define BT360_PRESET_STANDARD        0u
#define BT360_PRESET_SWITCH_ABXY     1u
#define BT360_PRESET_SWAP_SHOULDERS  2u

/* A2DP audio connection state */
#define BT360_AUDIO_STATE_IDLE       0u
#define BT360_AUDIO_STATE_CONNECTING 1u
#define BT360_AUDIO_STATE_CONNECTED  2u
#define BT360_AUDIO_STATE_STREAMING  3u

/* Audio status flags (packed inside BT360_IPC_AUDIO_STATUS.audioFlags) */
#define BT360_AFLAG_AVRCP_CONN       0x01u
#define BT360_AFLAG_AVRCP_ABSVOL     0x02u
#define BT360_AFLAG_COEX_MODE        0x04u
#define BT360_AFLAG_SWITCHING        0x08u

/* Battery info byte encoding (BT360_IPC_PORT_INFO.batteryInfo / BT360_IPC_DEVICE.reserved[0]):
 * 0xFF = unknown; otherwise bits 0..6 = percentage (0..100), bit 7 (0x80) = charging */
#define BT360_BATT_UNKNOWN           0xFFu
#define BT360_BATT_CHARGING_BIT      0x80u

#pragma pack(push, 1)
typedef struct _BT360_IPC_STATUS {
    uint32_t abiVersion;       /* BT360_IPC_ABI_VERSION */
    uint32_t structSize;       /* sizeof(BT360_IPC_STATUS) */
    uint8_t  dongleReady;      /* 1 if USB BT dongle attached & open */
    uint8_t  btStackWorking;   /* 1 if BTstack HCI_STATE_WORKING */
    uint8_t  scanning;         /* 1 if Classic+BLE scan is active */
    uint8_t  scanRemainingSec; /* Seconds left in current scan */
    uint8_t  connectedPads;    /* Active virtual XInput controllers (0..4) */
    uint8_t  pairedCount;      /* Persistent TLV entries in /Hdd1/bt360_keys.bin */
    uint8_t  a2dpVolume;       /* Digital PCM volume 0..100 */
    uint8_t  a2dpState;        /* BT360_AUDIO_STATE_* */
    uint16_t dongleVid;
    uint16_t donglePid;
    uint16_t dongleRev;
    uint8_t  localBdAddr[6];   /* Standard MSB-first MAC */
} BT360_IPC_STATUS;

typedef struct _BT360_IPC_DEVICE {
    uint8_t  bdAddr[6];
    uint8_t  addrType;         /* BT360_ADDR_* */
    uint8_t  padType;          /* BT360_PAD_TYPE (or 0xFE for Audio) */
    int8_t   rssi;
    uint8_t  isConnected;
    uint8_t  isPaired;
    uint8_t  userIndex;        /* XInput player 0..3, or 0xFF if not bound */
    char     name[BT360_IPC_NAME_LEN];
    uint8_t  deviceClass;      /* BT360_DEV_CLASS_GAMEPAD / BT360_DEV_CLASS_AUDIO */
    uint8_t  reserved[3];
} BT360_IPC_DEVICE;

typedef struct _BT360_IPC_PORT_INFO {
    uint8_t  active;           /* 1 if virtual pad bound to this port */
    uint8_t  isUsb;            /* 1 if wired USB HID, 0 if Bluetooth */
    uint8_t  padType;          /* BT360_PAD_TYPE */
    uint8_t  userIndex;        /* XInput player 0..3 */
    uint8_t  deviceId[6];      /* BD_ADDR (BT) or {0xFE,0xED,vidHi,vidLo,pidHi,pidLo} (USB) */
    uint8_t  hasCustomRemap;   /* 1 if non-default remap profile exists */
    uint8_t  batteryInfo;      /* BT360_BATT_UNKNOWN or (pct 0..100 | BT360_BATT_CHARGING_BIT) */
    char     name[BT360_IPC_NAME_LEN];
} BT360_IPC_PORT_INFO;

typedef struct _BT360_REMAP_PROFILE {
    uint8_t  inUse;
    uint8_t  isUsb;
    uint8_t  deviceId[6];      /* Key: BD_ADDR or {0xFE,0xED,vidHi,vidLo,pidHi,pidLo} */
    uint8_t  btnMap[BT360_REMAP_INPUT_COUNT]; /* btnMap[physInput] = outInput (0..16, or 0xFF=none) */
    uint8_t  deadzonePct;      /* 0..30 (%) */
    uint8_t  flags;            /* BT360_REMAP_FLAG_* */
    uint8_t  reserved[1];
} BT360_REMAP_PROFILE;

typedef struct _BT360_IPC_AUDIO_STATUS {
    uint8_t  state;            /* BT360_AUDIO_STATE_* */
    uint8_t  volume;           /* 0..100 */
    uint8_t  muted;            /* 0 or 1 */
    uint8_t  captureEnabled;   /* 0 or 1 (user toggle) */
    uint8_t  captureActive;    /* 1 if kernel MEC hook registered and capturing */
    uint8_t  testToneActive;   /* 1 if 440 Hz test tone playing */
    uint8_t  bitpool;          /* Current negotiated SBC bitpool (32..53) */
    uint8_t  audioFlags;       /* BT360_AFLAG_* */
    uint8_t  bdAddr[6];
    uint16_t sampleRate;       /* e.g. 48000 or 44100 */
    uint32_t framesSent;       /* SBC media packets sent */
    uint32_t mecCallbacks;     /* Kernel MEC frames captured */
    char     deviceName[BT360_IPC_NAME_LEN];
} BT360_IPC_AUDIO_STATUS;

/* Adapter diagnosis for the Manager's welcome wizard (ordinal 25, added in v3.2.5: older plugins lack it) */
typedef struct _BT360_IPC_USB_DIAG {
    uint32_t structSize;       /* sizeof(BT360_IPC_USB_DIAG) as filled by the plugin */
    uint32_t nowTick;          /* plugin GetTickCount() when filled, to age the ticks below */
    uint32_t matchTick;        /* last time a Bluetooth adapter was accepted, 0 = never */
    uint32_t skipTick;         /* last time an adapter-like device was rejected, 0 = never */
    uint16_t skipVid;
    uint16_t skipPid;
    uint8_t  skipClass[4];     /* device class, interface class/subclass/protocol */
    uint16_t hciManufacturer;  /* Bluetooth SIG company id from Read_Local_Version, 0xFFFF unknown */
    uint16_t reserved;
} BT360_IPC_USB_DIAG;

/* Raw HID capture for the Manager's "Send my controller" (ordinal 26, added in v3.3.0: older plugins lack it).
 * Each call arms the capture of that port for 3 s, so it costs nothing while the Manager is not polling. */
#define BT360_CAP_DESC_MAX    1024u
#define BT360_CAP_REPORTS     8u
#define BT360_CAP_REPORT_MAX  80u
typedef struct _BT360_IPC_RAW_REPORT {
    uint8_t  used;
    uint8_t  len;              /* bytes in data; data[0] is the report ID when hasReportIds */
    uint16_t count;            /* reports seen for this ID since the capture was armed (wraps) */
    uint8_t  data[BT360_CAP_REPORT_MAX];
} BT360_IPC_RAW_REPORT;

typedef struct _BT360_IPC_RAW_CAPTURE {
    uint32_t structSize;       /* sizeof(BT360_IPC_RAW_CAPTURE) as filled by the plugin */
    uint8_t  isUsb;
    uint8_t  padType;          /* BT360_PAD_TYPE */
    uint8_t  hasReportIds;     /* descriptor declares report IDs: one entry per ID, else one entry */
    uint8_t  reserved;
    uint8_t  deviceId[6];      /* BD_ADDR (BT) or {0xFE,0xED,vidHi,vidLo,pidHi,pidLo} (USB) */
    uint16_t descLen;          /* full HID descriptor length (desc holds the first BT360_CAP_DESC_MAX bytes) */
    char     name[BT360_IPC_NAME_LEN];
    uint8_t  desc[BT360_CAP_DESC_MAX];
    BT360_IPC_RAW_REPORT reports[BT360_CAP_REPORTS];
} BT360_IPC_RAW_CAPTURE;
#pragma pack(pop)

/* Exported ordinal numbers (match src/bt360.def) */
#define BT360_ORD_GET_STATUS          1u
#define BT360_ORD_START_SCAN          2u
#define BT360_ORD_STOP_SCAN           3u
#define BT360_ORD_GET_DISCOVERED      4u
#define BT360_ORD_GET_PAIRED          5u
#define BT360_ORD_CONNECT_DEVICE      6u
#define BT360_ORD_DISCONNECT_DEVICE   7u
#define BT360_ORD_FORGET_DEVICE       8u
#define BT360_ORD_GET_VOLUME          9u
#define BT360_ORD_SET_VOLUME          10u
#define BT360_ORD_GET_ACTIVE_PORTS    11u
#define BT360_ORD_TEST_RUMBLE         12u
#define BT360_ORD_GET_REMAP_PROFILE   13u
#define BT360_ORD_SET_REMAP_PROFILE   14u
#define BT360_ORD_RESET_REMAP_PROFILE 15u
#define BT360_ORD_APPLY_REMAP_PRESET  16u
#define BT360_ORD_SET_REMAP_BYPASS    17u
#define BT360_ORD_GET_RAW_PORT_STATE  18u
#define BT360_ORD_GET_AUDIO_STATUS    19u
#define BT360_ORD_CONNECT_AUDIO       20u
#define BT360_ORD_DISCONNECT_AUDIO    21u
#define BT360_ORD_SET_MUTE            22u
#define BT360_ORD_SET_AUDIO_CAPTURE   23u
#define BT360_ORD_PLAY_TEST_TONE      24u
#define BT360_ORD_GET_USB_DIAG        25u
#define BT360_ORD_GET_RAW_CAPTURE     26u
#define BT360_ORD_MUSIC_COMMAND       27u /* added in the music prototype: older plugins lack it */
#define BT360_ORD_MUSIC_GET_STATUS    28u /* music prototype too */
#define BT360_ORD_GET_VERSION         29u /* added in v3.4.1: older plugins lack it */

/* Music folder player commands (ordinal 27). The folder lives in Hdd1:\bt360_music.cfg (text, e.g. Hdd1:\Music). */
#define BT360_MUSIC_PLAY              1u  /* scan the folder and play it from the first song */
#define BT360_MUSIC_NEXT              2u  /* next song; starts the folder when nothing is playing */
#define BT360_MUSIC_PREV              3u
#define BT360_MUSIC_PAUSE             4u  /* pause / resume; starts the folder when nothing is playing */
#define BT360_MUSIC_SHUFFLE           5u  /* shuffle on / off */
#define BT360_MUSIC_VOL_UP            6u  /* music volume +5% */
#define BT360_MUSIC_VOL_DOWN          7u
#define BT360_MUSIC_GAME_VOL_UP       8u  /* game audio volume +5% (what the console plays, in the headset) */
#define BT360_MUSIC_GAME_VOL_DOWN     9u
#define BT360_MUSIC_STOP              10u /* stop and close the song (the Guide panel's stop button) */

#define BT360_MUSIC_LEVELS            32u
#define BT360_MUSIC_STATE_STOPPED     0u
#define BT360_MUSIC_STATE_PLAYING     1u
#define BT360_MUSIC_STATE_PAUSED      2u

/* Ordinal 28. Strings are UTF-8. Asking for it keeps the plugin refreshing it (every 0.5 s) for 3 s. */
typedef struct _BT360_IPC_MUSIC_STATUS {
    uint32_t structSize;       /* sizeof(BT360_IPC_MUSIC_STATUS) as filled by the plugin */
    uint32_t state;            /* BT360_MUSIC_STATE_* */
    uint32_t shuffle;
    uint32_t index;            /* 1-based song number in the folder, 0 = unknown */
    uint32_t count;            /* songs found in the folder */
    uint32_t elapsedMs;        /* counted by the plugin while playing */
    uint32_t durationMs;       /* 0 = unknown */
    uint32_t musicVol;         /* 0..100 */
    uint8_t  levels[BT360_MUSIC_LEVELS]; /* headset output level history, oldest first, 0..100 */
    char     title[64];
    char     artist[64];       /* the song's folder name ("" at the top of the folder) */
    uint32_t gameVol;          /* 0..100 */
} BT360_IPC_MUSIC_STATUS;

#ifdef __cplusplus
extern "C" {
#endif

BOOL  Bt360Ipc_GetStatus(BT360_IPC_STATUS* outStatus);
BOOL  Bt360Ipc_StartScan(DWORD durationSec);
BOOL  Bt360Ipc_StopScan(VOID);
BOOL  Bt360Ipc_GetDiscoveredDevices(BT360_IPC_DEVICE* outList, DWORD maxCount, DWORD* outCount);
BOOL  Bt360Ipc_GetPairedDevices(BT360_IPC_DEVICE* outList, DWORD maxCount, DWORD* outCount);
BOOL  Bt360Ipc_ConnectDevice(const BYTE bdAddr[6], BYTE addrType);
BOOL  Bt360Ipc_DisconnectDevice(const BYTE bdAddr[6]);
BOOL  Bt360Ipc_ForgetDevice(const BYTE bdAddr[6]);
DWORD Bt360Ipc_GetVolume(VOID);
BOOL  Bt360Ipc_SetVolume(DWORD volume0to100);

BOOL  Bt360Ipc_GetActivePorts(BT360_IPC_PORT_INFO outPorts[4]);
BOOL  Bt360Ipc_TestRumble(DWORD userIndex, BYTE leftMotor, BYTE rightMotor, DWORD durationMs);
BOOL  Bt360Ipc_GetRemapProfile(const BYTE deviceId[6], BT360_REMAP_PROFILE* outProfile);
BOOL  Bt360Ipc_SetRemapProfile(const BT360_REMAP_PROFILE* profile);
BOOL  Bt360Ipc_ResetRemapProfile(const BYTE deviceId[6]);
BOOL  Bt360Ipc_ApplyRemapPreset(const BYTE deviceId[6], BYTE isUsb, DWORD presetId);
BOOL  Bt360Ipc_SetRemapBypass(BOOL enable);
BOOL  Bt360Ipc_GetRawPortState(DWORD userIndex, XINPUT_GAMEPAD* outRaw, XINPUT_GAMEPAD* outMapped);

BOOL  Bt360Ipc_GetAudioStatus(BT360_IPC_AUDIO_STATUS* outStatus);
BOOL  Bt360Ipc_ConnectAudio(const BYTE bdAddr[6]);
BOOL  Bt360Ipc_DisconnectAudio(VOID);
BOOL  Bt360Ipc_SetMute(BOOL mute);
BOOL  Bt360Ipc_SetAudioCapture(BOOL enable);
BOOL  Bt360Ipc_PlayTestTone(VOID);
BOOL  Bt360Ipc_GetUsbDiag(BT360_IPC_USB_DIAG* outDiag);
BOOL  Bt360Ipc_GetRawCapture(DWORD userIndex, BT360_IPC_RAW_CAPTURE* outCapture);
BOOL  Bt360Ipc_MusicCommand(DWORD cmd);
BOOL  Bt360Ipc_MusicGetStatus(BT360_IPC_MUSIC_STATUS* outStatus);
BOOL  Bt360Ipc_GetVersion(char* out, DWORD cap);   /* BLUE360_VERSION of the loaded plugin */

#ifdef __cplusplus
}
#endif

#endif /* BT360_IPC_H */
