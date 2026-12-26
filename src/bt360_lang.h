#ifndef BT360_LANG_H
#define BT360_LANG_H

#include <xtl.h>
#include <stdint.h>

/* User-visible notification texts of the plugin (Spanish / English / Portuguese, Latin-1 for XNotify) */
typedef enum _BT_LSTR {
    BL_DEV_CONNECTED = 0,      /* "%s" */
    BL_DEV_DISCONNECTED,       /* "%s" */
    BL_PAD_CONNECTED,          /* "%s", player number */
    BL_USB_PAD_CONNECTED,      /* "%s", player number */
    BL_USB_PAD_DISCONNECTED,
    BL_SCANNING,
    BL_SCAN_STOPPED,
    BL_ADAPTER_READY,
    BL_ADAPTER_REMOVED,
    BL_DS3_PAIRED_UNPLUG,
    BL_DS4_PAIRED_UNPLUG,
    BL_DS3_PAIRED_READY,
    BL_UNMUTED,
    BL_MUTED,
    BL_AUDIO_DEFAULT_NAME,
    BL_BLE_LIMIT,              /* "%s": the pad that could not connect */
    BL_USB_BLOCKED,
    BL_MUSIC_EMPTY,            /* "%s": folder */
    BL_MUSIC_SHUFFLE_ON,
    BL_MUSIC_SHUFFLE_OFF,
    BL_MUSIC_FAILED,           /* error code */
    BL_MUSIC_VOLUMES,          /* music percent, game percent */
    BL_GUIDE_ROW,              /* Multimedia Blue360 in the Guide */
    BL_GUIDE_MUSIC_VOL,
    BL_GUIDE_GAME_VOL,
    BL_GUIDE_PLAY_ALL,
    BL_BATTERY_LOW,            /* "%s", percent */
    BL_REPLUG_ADAPTER,
    BL_COUNT
} BT_LSTR;

#ifdef __cplusplus
extern "C" {
#endif

/* Language chosen in BT360 Manager (byte 2 of Hdd1:\bt360_theme.cfg: 1 ES, 2 EN, 3 PT; default ES). PASSIVE_LEVEL only. */
const char* BtLang_Str(BT_LSTR id);

/* Format a localized string and show it as a native Xbox toast */
VOID BtLang_Notify(BT_LSTR id, ...);

/* Manager options from the same file (PASSIVE_LEVEL only) */
BOOL BtCfg_AudioAutoReconnect(VOID);              /* FALSE when the user turned headset auto-reconnect off */
BOOL BtCfg_PreferredAudio(uint8_t outAddr[6]);    /* TRUE + address when a headset is set to connect first */

#ifdef __cplusplus
}
#endif

#endif /* BT360_LANG_H */
