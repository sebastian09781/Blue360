#include "bt360_lang.h"
#include "bt360_xinput.h"
#include "krnl_usbd.h"
#include <stdarg.h>
#include <stdint.h>
#include <string.h>

/* Written by BT360 Manager: byte 0 = user setting, byte 1 = menu sounds, byte 2 = effective language,
 * byte 3 = 1 to disable headset auto-reconnect, bytes 4..9 = preferred headset BD_ADDR (all 0 = last used) */
#define BT_LANG_CFG_PATH "\\Device\\Harddisk0\\Partition1\\bt360_theme.cfg"
#define BT_LANG_ES 0u
#define BT_LANG_EN 1u
#define BT_LANG_PT 2u

/* Latin-1 escapes (XNotify maps each byte to the same Unicode code point). Escapes are split with
 * string concatenation so a following hex-looking letter is never swallowed by "\x..". */
static const char* const g_langStr[BL_COUNT][3] = {
    { "%s conectado",                                   "%s connected",                                  "%s conectado" },
    { "%s desconectado",                                "%s disconnected",                               "%s desconectado" },
    { "%s conectado (Jugador %u)",                      "%s connected (Player %u)",                      "%s conectado (Jogador %u)" },
    { "%s por cable conectado (Jugador %u)",            "Wired %s connected (Player %u)",                "%s com fio conectado (Jogador %u)" },
    { "Control por cable desconectado",                 "Wired controller disconnected",                 "Controle com fio desconectado" },
    { "Buscando controles y aud\xED" "fonos Bluetooth...", "Searching for Bluetooth controllers and headphones...", "Procurando controles e fones Bluetooth..." },
    { "B\xFA" "squeda Bluetooth terminada",             "Bluetooth search finished",                     "Busca Bluetooth conclu\xED" "da" },
    { "Adaptador Bluetooth listo",                      "Bluetooth adapter ready",                       "Adaptador Bluetooth pronto" },
    { "Adaptador Bluetooth desconectado",               "Bluetooth adapter disconnected",                "Adaptador Bluetooth desconectado" },
    { "DualShock 3 vinculado. Desconecta el cable y pulsa PS", "DualShock 3 paired. Unplug the cable and press PS", "DualShock 3 pareado. Desconecte o cabo e aperte PS" },
    { "DualShock 4 vinculado. Desconecta el cable y pulsa PS", "DualShock 4 paired. Unplug the cable and press PS", "DualShock 4 pareado. Desconecte o cabo e aperte PS" },
    { "DualShock 3 vinculado. Listo por cable y Bluetooth",   "DualShock 3 paired. Ready wired and wireless",  "DualShock 3 pareado. Pronto com fio e sem fio" },
    { "Audio activado",                                 "Audio on",                                      "\xC1" "udio ativado" },
    { "Audio silenciado",                               "Audio muted",                                   "\xC1" "udio mudo" },
    { "Aud\xED" "fonos Bluetooth",                       "Bluetooth headphones",                          "Fones Bluetooth" },
    { "Tu adaptador solo admite 1 control BLE. Desconecta el otro para usar %s",
      "Your adapter supports only 1 BLE controller. Disconnect the other one to use %s",
      "Seu adaptador s\xF3 aceita 1 controle BLE. Desconecte o outro para usar %s" },
    { "Control USB no disponible: con\xE9" "ctalo antes que los Bluetooth (o reinicia la consola)",
      "USB controller unavailable: plug it in before the Bluetooth ones (or restart the console)",
      "Controle USB indispon\xED" "vel: conecte-o antes dos Bluetooth (ou reinicie o console)" },
    { "No hay canciones MP3 en %s",                     "No MP3 songs in %s",                            "Nenhuma m\xFA" "sica MP3 em %s" },
    { "Orden aleatorio activado",                       "Shuffle on",                                    "Ordem aleat\xF3" "ria ativada" },
    { "Orden aleatorio desactivado",                    "Shuffle off",                                   "Ordem aleat\xF3" "ria desativada" },
    { "No se pudo reproducir la m\xFA" "sica (error %lu)", "Could not play the music (error %lu)",         "N\xE3" "o foi poss\xED" "vel tocar a m\xFA" "sica (erro %lu)" },
    { "M\xFA" "sica %lu%%  \xB7  Juego %lu%%",          "Music %lu%%  \xB7  Game %lu%%",                 "M\xFA" "sica %lu%%  \xB7  Jogo %lu%%" },
    { "Reproductor Blue360",                            "Blue360 Player",                                "Reprodutor Blue360" },
    { "Volumen de la m\xFA" "sica",                     "Music volume",                                  "Volume da m\xFA" "sica" },
    { "Volumen del juego",                              "Game volume",                                   "Volume do jogo" },
    { "Reproducir mi m\xFA" "sica",                     "Play my music",                                 "Tocar minhas m\xFA" "sicas" },
    { "Bater\xED" "a baja: %s (%u%%)",                  "Low battery: %s (%u%%)",                        "Bateria fraca: %s (%u%%)" },
    { "Desconecta y vuelve a conectar el adaptador Bluetooth", "Unplug the Bluetooth adapter and plug it back in",
      "Desconecte e conecte de novo o adaptador Bluetooth" }
};

static uint8_t g_langCached  = BT_LANG_ES;
static DWORD   g_langReadTick = 0;
static BOOL    g_langLoaded  = FALSE;
static BOOL    g_cfgAutoOff  = FALSE;
static uint8_t g_cfgPrefAudio[6];

static uint8_t lang_current(VOID) {
    ANSI_STRING       pathStr;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK   iosb;
    HANDLE            hFile = NULL;
    NTSTATUS          st;
    uint8_t           cfg[10];
    DWORD             now = GetTickCount();

    /* Re-read at most every 3 s so a change in the Manager applies to the next toast / reconnect */
    if (g_langLoaded && (now - g_langReadTick) < 3000u) {
        return g_langCached;
    }
    g_langLoaded   = TRUE;
    g_langReadTick = now;

    pathStr.Length        = (USHORT)strlen(BT_LANG_CFG_PATH);
    pathStr.MaximumLength = (USHORT)(pathStr.Length + 1u);
    pathStr.Buffer        = (PCHAR)BT_LANG_CFG_PATH;
    oa.RootDirectory      = NULL;
    oa.ObjectName         = &pathStr;
    oa.Attributes         = OBJ_CASE_INSENSITIVE;

    st = NtCreateFile(&hFile, GENERIC_READ | SYNCHRONIZE, &oa, &iosb, NULL, FILE_ATTRIBUTE_NORMAL,
                      FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN,
                      FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
    if (NT_SUCCESS(st) && hFile != NULL) {
        memset(cfg, 0, sizeof(cfg));
        st = NtReadFile(hFile, NULL, NULL, NULL, &iosb, cfg, (ULONG)sizeof(cfg), NULL);
        NtClose(hFile);
        if (NT_SUCCESS(st) && iosb.Information >= 3u && cfg[2] >= 1u && cfg[2] <= 3u) {
            g_langCached = (uint8_t)(cfg[2] - 1u);
        }
        if (NT_SUCCESS(st)) {
            /* Older 3-byte files leave these zeroed: auto-reconnect on, no preferred headset */
            g_cfgAutoOff = (iosb.Information >= 4u && cfg[3] == 1u) ? TRUE : FALSE;
            memset(g_cfgPrefAudio, 0, sizeof(g_cfgPrefAudio));
            if (iosb.Information >= 10u) {
                memcpy(g_cfgPrefAudio, &cfg[4], 6u);
            }
        }
    }
    return g_langCached;
}

BOOL BtCfg_AudioAutoReconnect(VOID) {
    (VOID)lang_current();
    return g_cfgAutoOff ? FALSE : TRUE;
}

BOOL BtCfg_PreferredAudio(uint8_t outAddr[6]) {
    (VOID)lang_current();
    memcpy(outAddr, g_cfgPrefAudio, 6u);
    return (outAddr[0] | outAddr[1] | outAddr[2] | outAddr[3] | outAddr[4] | outAddr[5]) != 0u ? TRUE : FALSE;
}

const char* BtLang_Str(BT_LSTR id) {
    if ((unsigned)id >= (unsigned)BL_COUNT) {
        return "";
    }
    return g_langStr[id][lang_current()];
}

VOID BtLang_Notify(BT_LSTR id, ...) {
    char    text[96];
    va_list args;
    int     n;

    va_start(args, id);
    n = RtlVsnprintf(text, sizeof(text) - 1u, BtLang_Str(id), args);
    va_end(args);
    if (n < 0 || n >= (int)(sizeof(text) - 1u)) {
        n = (int)(sizeof(text) - 1u);
    }
    text[n] = '\0';
    BtXInput_NotifyAscii(text);
}
