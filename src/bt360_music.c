/*
 * BT360 music folder player.
 *
 * Plays the MP3 songs of the folder named in Hdd1:\bt360_music.cfg (default Hdd1:\Music) on its own, so the music
 * keeps going when the title that started it exits (the console's player, XMP, drops a title's playlist then):
 *   - the music thread (a system thread, like the BT worker) reads the file, decodes it with minimp3
 *     (third_party/minimp3, CC0), resamples it to the A2DP rate and queues it in g_ring;
 *   - the audio code mixes g_ring into the headset stream (BtMusic_Mix, called from fill_pcm_frame).
 * So the music is heard on the Bluetooth headset only, never on the TV.
 */
#include "bt360_music.h"
#include "bt360_ipc.h"
#include "bt360_log.h"
#include "bt360_lang.h"
#include "bt360_xinput.h"
#include "bt360_audio.h"
#include "krnl_usbd.h"
#include "minimp3.h"
#include <string.h>

#define MUS_CFG_PATH     "\\Device\\Harddisk0\\Partition1\\bt360_music.cfg"
#define MUS_DEFAULT_DIR  "Hdd1:\\Music"
#define MUS_LINK         "Bt360Mus:"
#define MUS_MAX_SONGS    200u  /* shortcut: fixed cap and static pools; move to a heap list if folders get bigger */
#define MUS_REL_MAX      128u  /* path below the folder */
#define MUS_MAX_DEPTH    3
#define MUS_RING_FRAMES  16384u /* ~0.35 s: how late a song change is heard */
#define MUS_RING_MASK    (MUS_RING_FRAMES - 1u)
#define MUS_RING_ROOM    4096u  /* free frames needed to decode one more MP3 frame (8 kHz -> 48 kHz is 3456) */
#define MUS_LEVEL_FRAMES 1470u  /* one bar of the Manager's meter every ~32 ms */

NTSTATUS ObCreateSymbolicLink(PANSI_STRING SymbolicLinkName, PANSI_STRING DeviceName);
NTSTATUS ObDeleteSymbolicLink(PANSI_STRING SymbolicLinkName);

/* Song list (music thread only) */
static char  g_dev[MAX_PATH];                    /* the folder as a device path */
static char  g_rel[MUS_MAX_SONGS][MUS_REL_MAX];  /* "Album\Song.mp3", below g_dev */
static DWORD g_size[MUS_MAX_SONGS];
static DWORD g_order[MUS_MAX_SONGS];             /* play order: identity, or a shuffle */
static DWORD g_rand = 0;

/* State the Manager reads */
static volatile DWORD g_state   = BT360_MUSIC_STATE_STOPPED;
static volatile DWORD g_shuffle = 0;
static volatile DWORD g_musVol  = 80;
static volatile DWORD g_gameVol = 100;
static volatile DWORD g_count   = 0;
static volatile DWORD g_pos     = 0;             /* index into g_order */
static volatile DWORD g_durMs   = 0;
static volatile LONG  g_played  = 0;             /* frames of this song mixed so far */
static char           g_title[64];               /* UTF-8 */
static char           g_artist[64];
static char           g_titleA[64];              /* Latin-1, for the toasts */

/* Decoded PCM, music thread -> audio code (SPSC; a song change moves the reader with g_skipTo/g_skipSeq) */
static int16_t           g_ring[MUS_RING_FRAMES * 2u];
static volatile uint32_t g_ringW   = 0;
static volatile uint32_t g_ringR   = 0;
static volatile uint32_t g_skipTo  = 0;
static volatile LONG     g_skipSeq = 0;
static LONG              g_skipSeen = 0;
static volatile uint8_t  g_lv[BT360_MUSIC_LEVELS];
static uint32_t          g_lvPos = 0, g_lvFrames = 0;
static int32_t           g_lvPeak = 0;

/* Decoder (music thread only) */
static mp3dec_t g_dec;
static HANDLE   g_file = NULL;
static BOOL     g_eof  = TRUE;
static uint8_t  g_in[16384];
static DWORD    g_inLen = 0, g_inOff = 0;
static DWORD    g_dataBytes = 0;                 /* file size without the ID3v2 tag */
static int16_t  g_tmp[MINIMP3_MAX_SAMPLES_PER_FRAME];
static int16_t  g_blk[(MINIMP3_MAX_SAMPLES_PER_FRAME / 2 + 1) * 2]; /* frame 0 = last frame of the previous block */
static uint32_t g_blkFrames = 0;
static uint32_t g_blkPos    = 0;                 /* 16.16 position in g_blk */
static uint32_t g_step      = 65536u;
static NTSTATUS g_lastErr   = 0;

__declspec(align(16)) static BYTE g_musicEvent[32];
static volatile LONG g_musicCmd   = 0;
static BOOL          g_musicReady = FALSE;

static BOOL prefix_ci(const char* s, const char* prefix) {
    while (*prefix != '\0') {
        char a = *s++, b = *prefix++;
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != b) return FALSE;
    }
    return TRUE;
}

/* Folder as the user writes it (Hdd1:\Music, Usb0:\Music or a \Device\... path), from the cfg or the default */
static VOID read_folder(char* out, size_t cap) {
    ANSI_STRING       pathStr;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK   iosb;
    HANDLE            hFile = NULL;
    size_t            n = 0;

    RtlInitAnsiString(&pathStr, MUS_CFG_PATH);
    oa.RootDirectory = NULL;
    oa.ObjectName    = &pathStr;
    oa.Attributes    = OBJ_CASE_INSENSITIVE;
    if (NT_SUCCESS(NtCreateFile(&hFile, GENERIC_READ | SYNCHRONIZE, &oa, &iosb, NULL, FILE_ATTRIBUTE_NORMAL,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN,
                                FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE)) && hFile != NULL) {
        if (NT_SUCCESS(NtReadFile(hFile, NULL, NULL, NULL, &iosb, out, (ULONG)(cap - 1u), NULL))) {
            n = (size_t)iosb.Information;
        }
        NtClose(hFile);
    }
    out[n] = '\0';
    while (n > 0u && (out[n - 1u] == '\r' || out[n - 1u] == '\n' || out[n - 1u] == ' ' || out[n - 1u] == '\\')) {
        out[--n] = '\0';
    }
    if (n == 0u) {
        strcpy_s(out, cap, MUS_DEFAULT_DIR);
    }
}

static BOOL folder_to_device(const char* folder, char* dev, size_t cap) {
    static const char* const kMap[4][2] = {
        { "Hdd1:", "\\Device\\Harddisk0\\Partition1" },
        { "Usb0:", "\\Device\\Mass0" },
        { "Usb1:", "\\Device\\Mass1" },
        { "Usb2:", "\\Device\\Mass2" }
    };
    int i;
    for (i = 0; i < 4; i++) {
        if (prefix_ci(folder, kMap[i][0])) {
            return (RtlSnprintf(dev, cap, "%s%s", kMap[i][1], folder + 5) > 0) ? TRUE : FALSE;
        }
    }
    if (prefix_ci(folder, "\\Device\\")) {
        return (strcpy_s(dev, cap, folder) == 0) ? TRUE : FALSE;
    }
    return FALSE;
}

/* Bt360Mus: -> the folder, for xapi's FindFirstFile (the songs themselves are opened by device path) */
static BOOL mount_link(const char* dev) {
    static const char* const kLinks[2] = { "\\System??\\" MUS_LINK, "\\??\\" MUS_LINK };
    ANSI_STRING link, target;
    NTSTATUS    st[2];
    int         i;

    RtlInitAnsiString(&target, dev);
    for (i = 0; i < 2; i++) {
        RtlInitAnsiString(&link, kLinks[i]);
        ObDeleteSymbolicLink(&link); /* a link from an earlier folder may exist */
        st[i] = ObCreateSymbolicLink(&link, &target);
    }
    BtLog_Printf("MUSIC: %s -> %s (System??=0x%08lX, ??=0x%08lX)", MUS_LINK, dev,
                 (unsigned long)st[0], (unsigned long)st[1]);
    return (NT_SUCCESS(st[0]) || NT_SUCCESS(st[1])) ? TRUE : FALSE;
}

static VOID add_song(const char* rel, const char* name, DWORD size) {
    size_t n = strlen(name);
    if (n < 5u || !prefix_ci(name + n - 4u, ".mp3")) return;
    if (strlen(rel) + n >= MUS_REL_MAX) {
        BtLog_Printf("MUSIC: ruta muy larga, omitida: %s%s", rel, name);
        return;
    }
    RtlSnprintf(g_rel[g_count], MUS_REL_MAX, "%s%s", rel, name);
    g_size[g_count] = size;
    g_count++;
}

/* rel is "" or "Album\" (relative to Bt360Mus:) */
static VOID scan_dir(const char* rel, int depth) {
    char             pattern[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE           f;

    if (RtlSnprintf(pattern, sizeof(pattern), MUS_LINK "\\%s*", rel) <= 0) return;
    f = FindFirstFileA(pattern, &fd);
    if (f == INVALID_HANDLE_VALUE) {
        if (depth == 0) BtLog_Printf("MUSIC: FindFirstFile(%s) fallo (err=%lu)", pattern, (unsigned long)GetLastError());
        return;
    }
    do {
        if (g_count >= MUS_MAX_SONGS) {
            BtLog_Printf("MUSIC: tope de %u canciones alcanzado", (unsigned)MUS_MAX_SONGS);
            break;
        }
        if (fd.cFileName[0] == '.') continue;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u) {
            char sub[MAX_PATH];
            if (depth < MUS_MAX_DEPTH && RtlSnprintf(sub, sizeof(sub), "%s%s\\", rel, fd.cFileName) > 0) {
                scan_dir(sub, depth + 1);
            }
            continue;
        }
        add_song(rel, fd.cFileName, fd.nFileSizeLow);
    } while (FindNextFileA(f, &fd));
    FindClose(f);
}

/* File names are Latin-1; the Manager draws UTF-8 */
static VOID latin1_to_utf8(const char* s, char* out, size_t cap) {
    size_t n = 0;
    for (; *s != '\0' && n + 3u < cap; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x80u) {
            out[n++] = (char)c;
        } else {
            out[n++] = (char)(0xC0u | (c >> 6));
            out[n++] = (char)(0x80u | (c & 0x3Fu));
        }
    }
    out[n] = '\0';
}

/* "Tame Impala\Let It Happen.mp3" -> title "Let It Happen", artist "Tame Impala" (the folder) */
static VOID set_names(const char* rel) {
    const char* name = strrchr(rel, '\\');
    const char* dot;
    char        tmp[MUS_REL_MAX];
    size_t      n;

    name = (name != NULL) ? name + 1 : rel;
    dot  = strrchr(name, '.');
    n    = (dot != NULL) ? (size_t)(dot - name) : strlen(name);
    if (n >= sizeof(g_titleA)) n = sizeof(g_titleA) - 1u;
    memcpy(g_titleA, name, n);
    g_titleA[n] = '\0';
    latin1_to_utf8(g_titleA, g_title, sizeof(g_title));

    tmp[0] = '\0';
    if (name != rel) {
        const char* end = name - 1; /* the '\' before the name */
        const char* s   = end;
        while (s > rel && s[-1] != '\\') s--;
        n = (size_t)(end - s);
        memcpy(tmp, s, n);
        tmp[n] = '\0';
    }
    latin1_to_utf8(tmp, g_artist, sizeof(g_artist));
}

static VOID close_song(VOID) {
    if (g_file != NULL) {
        NtClose(g_file);
        g_file = NULL;
    }
    g_eof   = TRUE;
    g_inLen = 0;
    g_inOff = 0;
}

/* Keep the unread bytes and top g_in up from the file */
static VOID refill(VOID) {
    IO_STATUS_BLOCK iosb;
    if (g_inOff > 0u) {
        memmove(g_in, g_in + g_inOff, g_inLen - g_inOff);
        g_inLen -= g_inOff;
        g_inOff  = 0;
    }
    while (!g_eof && g_inLen < sizeof(g_in)) {
        if (!NT_SUCCESS(NtReadFile(g_file, NULL, NULL, NULL, &iosb, g_in + g_inLen, (ULONG)(sizeof(g_in) - g_inLen), NULL))
            || iosb.Information == 0u) {
            g_eof = TRUE;
        } else {
            g_inLen += (DWORD)iosb.Information;
        }
    }
}

static BOOL open_song(DWORD song) {
    char              path[MAX_PATH];
    ANSI_STRING       pathStr;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK   iosb;
    DWORD             tag = 0;

    close_song();
    if (RtlSnprintf(path, sizeof(path), "%s\\%s", g_dev, g_rel[song]) <= 0) return FALSE;
    RtlInitAnsiString(&pathStr, path);
    oa.RootDirectory = NULL;
    oa.ObjectName    = &pathStr;
    oa.Attributes    = OBJ_CASE_INSENSITIVE;
    g_lastErr = NtCreateFile(&g_file, GENERIC_READ | SYNCHRONIZE, &oa, &iosb, NULL, FILE_ATTRIBUTE_NORMAL,
                             FILE_SHARE_READ, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
    if (!NT_SUCCESS(g_lastErr) || g_file == NULL) {
        g_file = NULL;
        BtLog_Printf("MUSIC: no se pudo abrir %s (0x%08lX)", path, (unsigned long)g_lastErr);
        return FALSE;
    }
    g_eof = FALSE;
    refill();

    /* Skip the ID3v2 tag: the cover art in it can look like MP3 frames */
    if (g_inLen >= 10u && memcmp(g_in, "ID3", 3) == 0) {
        DWORD left;
        tag  = ((g_in[6] & 0x7Fu) << 21) | ((g_in[7] & 0x7Fu) << 14) | ((g_in[8] & 0x7Fu) << 7) | (g_in[9] & 0x7Fu);
        tag += ((g_in[5] & 0x10u) != 0u) ? 20u : 10u;
        left = tag;
        while (left > g_inLen - g_inOff && !g_eof) {
            left   -= g_inLen - g_inOff;
            g_inOff = g_inLen;
            refill();
        }
        g_inOff += (left < g_inLen - g_inOff) ? left : (g_inLen - g_inOff);
    }
    g_dataBytes = (g_size[song] > tag) ? g_size[song] - tag : 0u;

    mp3dec_init(&g_dec);
    g_blkFrames = 0;
    g_blkPos    = 0;
    g_blk[0]    = 0;
    g_blk[1]    = 0;
    g_durMs     = 0;
    set_names(g_rel[song]);
    return TRUE;
}

/* Next MP3 frame into g_blk[1..]: number of frames, 0 at the end of the song */
static uint32_t decode_block(VOID) {
    mp3dec_frame_info_t info;
    int                 samples, i;

    for (;;) {
        if (!g_eof && g_inLen - g_inOff < sizeof(g_in) / 2u) refill();
        if (g_inOff >= g_inLen) return 0;
        samples = mp3dec_decode_frame(&g_dec, g_in + g_inOff, (int)(g_inLen - g_inOff), g_tmp, &info);
        if (info.frame_bytes == 0) {
            if (g_eof) return 0;
            if (g_inOff == 0u && g_inLen == sizeof(g_in)) g_inOff = g_inLen; /* 16 KB with no frame in it: drop it */
            refill();
            continue;
        }
        g_inOff += (DWORD)info.frame_bytes;
        if (samples <= 0 || info.hz <= 0) continue; /* skipped junk */

        /* shortcut: size / first frame's bitrate, so VBR songs show an estimate */
        if (g_durMs == 0u && info.bitrate_kbps > 0) {
            g_durMs = (g_dataBytes / (DWORD)info.bitrate_kbps) * 8u;
            BtLog_Printf("MUSIC: %s | %d Hz, %d canales, %d kbps, %lu s", g_titleA, info.hz, info.channels,
                         info.bitrate_kbps, (unsigned long)(g_durMs / 1000u));
        }
        g_step = ((uint32_t)info.hz << 16) / (uint32_t)BtAudio_GetSampleRate();
        for (i = 0; i < samples; i++) {
            int src = (info.channels == 2) ? i * 2 : i;
            g_blk[(i + 1) * 2]     = g_tmp[src];
            g_blk[(i + 1) * 2 + 1] = g_tmp[(info.channels == 2) ? src + 1 : src];
        }
        return (uint32_t)samples;
    }
}

/* Point the reader at what is written from now on (a song picked by hand is heard at once) */
static VOID flush_ring(VOID) {
    g_skipTo = g_ringW;
    __lwsync();
    InterlockedIncrement(&g_skipSeq);
}

/* Play g_order[pos], or the first song after it that opens */
static BOOL play_from(DWORD pos) {
    DWORD tries;
    for (tries = 0; tries < g_count; tries++) {
        DWORD p = (pos + tries) % g_count;
        if (open_song(g_order[p])) {
            g_pos = p;
            InterlockedExchange(&g_played, 0);
            g_state = BT360_MUSIC_STATE_PLAYING;
            return TRUE;
        }
    }
    close_song();
    g_state = BT360_MUSIC_STATE_STOPPED;
    BtLang_Notify(BL_MUSIC_FAILED, (unsigned long)g_lastErr);
    return FALSE;
}

/* Decode until the ring is nearly full; at the end of a song go on with the next one */
static VOID produce(VOID) {
    for (;;) {
        uint32_t w = g_ringW;
        if (MUS_RING_FRAMES - (w - g_ringR) < MUS_RING_ROOM) return;
        if ((g_blkPos >> 16) >= g_blkFrames) {
            uint32_t got;
            g_blkPos -= g_blkFrames << 16;
            g_blk[0]  = g_blk[g_blkFrames * 2u];
            g_blk[1]  = g_blk[g_blkFrames * 2u + 1u];
            got = decode_block();
            if (got == 0u) {
                /* shortcut: the title and the clock switch ~0.35 s before the new song is heard */
                if (!play_from(g_pos + 1u)) return;
                continue;
            }
            g_blkFrames = got;
        }
        /* Linear resampler to the A2DP rate: sample k and k+1 of g_blk */
        while ((g_blkPos >> 16) < g_blkFrames) {
            uint32_t k    = g_blkPos >> 16;
            int32_t  frac = (int32_t)((g_blkPos & 0xFFFFu) >> 1);
            int32_t  l0 = g_blk[k * 2u], r0 = g_blk[k * 2u + 1u];
            int32_t  l1 = g_blk[k * 2u + 2u], r1 = g_blk[k * 2u + 3u];
            uint32_t slot = (w & MUS_RING_MASK) * 2u;
            g_ring[slot]      = (int16_t)(l0 + (((l1 - l0) * frac) >> 15));
            g_ring[slot + 1u] = (int16_t)(r0 + (((r1 - r0) * frac) >> 15));
            w++;
            g_blkPos += g_step;
        }
        __lwsync(); /* samples before the index */
        g_ringW = w;
    }
}

static DWORD elapsed_ms(VOID) {
    DWORD f = (DWORD)g_played, rate = BtAudio_GetSampleRate();
    return (f / rate) * 1000u + ((f % rate) * 1000u) / rate;
}

/* Play order: 0..n-1, or a shuffle; keepCurrent puts the song now playing first */
static VOID make_order(BOOL keepCurrent) {
    DWORD i, cur = (keepCurrent && g_count > 0u) ? g_order[g_pos % g_count] : 0u;
    for (i = 0; i < g_count; i++) g_order[i] = i;
    g_pos = cur;
    if (g_shuffle == 0u || g_count < 2u) return;
    for (i = g_count - 1u; i > 0u; i--) {
        DWORD j, t;
        g_rand = g_rand * 1103515245u + 12345u;
        j = (g_rand >> 16) % (i + 1u);
        t = g_order[i];
        g_order[i] = g_order[j];
        g_order[j] = t;
    }
    g_pos = 0;
    if (!keepCurrent) return;
    for (i = 0; i < g_count; i++) {
        if (g_order[i] == cur) {
            g_order[i] = g_order[0];
            g_order[0] = cur;
            break;
        }
    }
}

static VOID start_folder(VOID) {
    char folder[MAX_PATH];

    g_state = BT360_MUSIC_STATE_STOPPED;
    close_song();
    read_folder(folder, sizeof(folder));
    g_count = 0;
    if (folder_to_device(folder, g_dev, sizeof(g_dev)) && mount_link(g_dev)) {
        scan_dir("", 0);
    }
    BtLog_Printf("MUSIC: %lu canciones en %s", (unsigned long)g_count, folder);
    if (g_count == 0u) {
        BtLang_Notify(BL_MUSIC_EMPTY, folder);
        return;
    }
    g_rand ^= GetTickCount();
    make_order(FALSE);
    flush_ring();
    play_from(0); /* no toast per song, play or pause: the Guide panel shows the state */
}

static VOID run_cmd(DWORD cmd) {
    BtLog_Printf("MUSIC: comando %lu (estado %lu)", (unsigned long)cmd, (unsigned long)g_state);

    if (cmd == BT360_MUSIC_STOP) {
        if (g_state != BT360_MUSIC_STATE_STOPPED) {
            g_state = BT360_MUSIC_STATE_STOPPED;
            flush_ring();
            close_song();
        }
        return;
    }
    if (cmd == BT360_MUSIC_PLAY || (g_state == BT360_MUSIC_STATE_STOPPED && cmd != BT360_MUSIC_SHUFFLE)) {
        start_folder();
    } else if (cmd == BT360_MUSIC_NEXT || cmd == BT360_MUSIC_PREV) {
        DWORD pos = g_pos;
        if (cmd == BT360_MUSIC_NEXT) {
            pos++;
        } else if (elapsed_ms() < 3000u) {
            pos += g_count - 1u; /* past 3 s, "previous" restarts the song */
        }
        flush_ring();
        play_from(pos);
    } else if (cmd == BT360_MUSIC_PAUSE) {
        g_state = (g_state == BT360_MUSIC_STATE_PLAYING) ? BT360_MUSIC_STATE_PAUSED : BT360_MUSIC_STATE_PLAYING;
    } else if (cmd == BT360_MUSIC_SHUFFLE) {
        g_shuffle ^= 1u;
        g_rand ^= GetTickCount();
        make_order(TRUE);
        BtLang_Notify(g_shuffle ? BL_MUSIC_SHUFFLE_ON : BL_MUSIC_SHUFFLE_OFF);
    }
}

static VOID MusicThread(PVOID param) {
    LARGE_INTEGER_K wait;
    (void)param;
    for (;;) {
        LONG cmd;
        BOOL streaming = (BtAudio_GetState() == BT360_AUDIO_STATE_STREAMING) ? TRUE : FALSE;
        /* While playing, top the ring up every 10 ms (it holds ~350 ms); paused or stopped, wait for a command */
        wait.QuadPart = streaming ? -100000LL : -1000000LL;
        KeWaitForSingleObject(g_musicEvent, 0u, 0u, FALSE,
                              (g_state == BT360_MUSIC_STATE_PLAYING) ? &wait : NULL);
        while ((cmd = InterlockedExchange(&g_musicCmd, 0)) != 0) {
            run_cmd((DWORD)cmd);
        }
        if (g_state == BT360_MUSIC_STATE_PLAYING && BtAudio_GetState() == BT360_AUDIO_STATE_STREAMING) {
            produce();
        }
    }
}

VOID BtMusic_Init(VOID) {
    HANDLE   hThread = NULL;
    ULONG    tid     = 0;
    NTSTATUS st;

    memset(g_musicEvent, 0, sizeof(g_musicEvent));
    KeInitializeEvent(g_musicEvent, 1u, FALSE);
    /* 64 KB: minimp3 keeps ~16 KB of scratch on the stack */
    st = ExCreateThread(&hThread, 0x10000u, &tid, XapiThreadStartup, MusicThread, NULL,
                        EX_CREATE_FLAG_SUSPENDED | EX_CREATE_FLAG_SYSTEM);
    if (!NT_SUCCESS(st) || hThread == NULL) {
        BtLog_Printf("MUSIC: no se pudo crear el hilo (0x%08lX)", (unsigned long)st);
        return;
    }
    XSetThreadProcessor(hThread, 4); /* with the BT worker; it runs at a higher priority and preempts the decoder */
    ResumeThread(hThread);
    NtClose(hThread);
    g_musicReady = TRUE;
}

static DWORD step_volume(DWORD v, BOOL up) {
    if (up) return (v >= 95u) ? 100u : v + 5u;
    return (v <= 5u) ? 0u : v - 5u;
}

VOID BtMusic_Command(DWORD cmd) {
    if (!g_musicReady || cmd < BT360_MUSIC_PLAY || cmd > BT360_MUSIC_STOP) return;
    /* Volumes are plain values the audio code reads: set them here, no need for the music thread */
    if (cmd == BT360_MUSIC_VOL_UP || cmd == BT360_MUSIC_VOL_DOWN) {
        g_musVol = step_volume(g_musVol, cmd == BT360_MUSIC_VOL_UP);
        return;
    }
    if (cmd == BT360_MUSIC_GAME_VOL_UP || cmd == BT360_MUSIC_GAME_VOL_DOWN) {
        g_gameVol = step_volume(g_gameVol, cmd == BT360_MUSIC_GAME_VOL_UP);
        return;
    }
    InterlockedExchange(&g_musicCmd, (LONG)cmd); /* a newer command replaces one not yet run */
    KeSetEvent(g_musicEvent, 0, FALSE);
}

VOID BtMusic_TickPassive(VOID) {
    static DWORD volToastTick = 0; /* last Guide volume step, 0 = no toast pending */
    DWORD        cmd = BtXInput_PollMusicHotkey();
    if (cmd != 0u) {
        BtMusic_Command(cmd);
        if (cmd >= BT360_MUSIC_VOL_UP) volToastTick = GetTickCount() | 1u;
    }
    /* One toast with both levels once the stick is let go, not one per step */
    if (volToastTick != 0u && GetTickCount() - volToastTick >= 600u) {
        volToastTick = 0;
        BtLang_Notify(BL_MUSIC_VOLUMES, (unsigned long)g_musVol, (unsigned long)g_gameVol);
    }
}

DWORD BtMusic_GetState(VOID) {
    return g_state;
}

DWORD BtMusic_GetVolume(VOID) {
    return g_musVol;
}

DWORD BtMusic_GetGameVolume(VOID) {
    return g_gameVol;
}

/* Audio code, per A2DP packet: add the queued music to the headset PCM */
VOID BtMusic_Mix(int16_t* dstStereo, uint32_t numFrames, uint32_t gainQ15) {
    uint32_t r, w, n, i;
    LONG     seq;

    if (g_state != BT360_MUSIC_STATE_PLAYING) return;
    seq = g_skipSeq;
    __lwsync();
    if (seq != g_skipSeen) {
        g_skipSeen = seq;
        g_ringR    = g_skipTo;
    }
    r = g_ringR;
    w = g_ringW;
    __lwsync(); /* the samples before w are written */
    n = ((int32_t)(w - r) > 0) ? w - r : 0u;
    if (n > numFrames) n = numFrames;
    for (i = 0; i < n; i++) {
        uint32_t slot = ((r + i) & MUS_RING_MASK) * 2u;
        int32_t  ml   = ((int32_t)g_ring[slot] * (int32_t)gainQ15) >> 15;
        int32_t  mr   = ((int32_t)g_ring[slot + 1u] * (int32_t)gainQ15) >> 15;
        int32_t  l    = dstStereo[i * 2u] + ml;
        int32_t  rr   = dstStereo[i * 2u + 1u] + mr;
        int32_t  a    = ((ml < 0) ? -ml : ml) + ((mr < 0) ? -mr : mr);
        if (a > g_lvPeak) g_lvPeak = a;
        dstStereo[i * 2u]      = (int16_t)((l > 32767) ? 32767 : (l < -32768) ? -32768 : l);
        dstStereo[i * 2u + 1u] = (int16_t)((rr > 32767) ? 32767 : (rr < -32768) ? -32768 : rr);
    }
    __lwsync(); /* done reading before the slots are handed back */
    g_ringR = r + n;
    InterlockedExchangeAdd(&g_played, (LONG)n);

    g_lvFrames += numFrames;
    if (g_lvFrames >= MUS_LEVEL_FRAMES) {
        int32_t lv = (g_lvPeak * 100) / 65536;
        g_lv[g_lvPos & (BT360_MUSIC_LEVELS - 1u)] = (uint8_t)((lv > 100) ? 100 : lv);
        g_lvPos++;
        g_lvFrames = 0;
        g_lvPeak   = 0;
    }
}

BOOL Bt360Ipc_MusicCommand(DWORD cmd) {
    BtMusic_Command(cmd);
    return g_musicReady;
}

BOOL Bt360Ipc_MusicGetStatus(BT360_IPC_MUSIC_STATUS* outStatus) {
    DWORD i, st = g_state;
    if (outStatus == NULL || !g_musicReady) return FALSE;
    memset(outStatus, 0, sizeof(*outStatus));
    outStatus->structSize = sizeof(*outStatus);
    outStatus->state      = st;
    outStatus->shuffle    = g_shuffle;
    outStatus->count      = g_count;
    outStatus->musicVol   = g_musVol;
    outStatus->gameVol    = g_gameVol;
    if (st != BT360_MUSIC_STATE_STOPPED) {
        outStatus->index      = g_pos + 1u;
        outStatus->elapsedMs  = elapsed_ms();
        outStatus->durationMs = g_durMs;
        memcpy(outStatus->title, g_title, sizeof(outStatus->title) - 1u);   /* last byte stays 0 */
        memcpy(outStatus->artist, g_artist, sizeof(outStatus->artist) - 1u);
        for (i = 0; i < BT360_MUSIC_LEVELS; i++) {
            outStatus->levels[i] = (st == BT360_MUSIC_STATE_PLAYING)
                                 ? g_lv[(g_lvPos + i) & (BT360_MUSIC_LEVELS - 1u)] : 0u;
        }
    }
    return TRUE;
}
