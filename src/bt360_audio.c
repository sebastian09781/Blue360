#include "bt360_audio.h"
#include "bt360_host.h"
#include "bt360_log.h"
#include "bt360_xinput.h"
#include "bt360_lang.h"
#include "bt360_music.h"
#include "krnl_usbd.h"
#include "hci.h"

#include "btstack_config.h"
#include "btstack_event.h"
#include "btstack_util.h"
#include "classic/sdp_client.h"
#include "classic/sdp_server.h"
#include "classic/avdtp.h"
#include "classic/a2dp_source.h"
#include "classic/avrcp.h"
#include "classic/avrcp_controller.h"
#include "classic/avrcp_target.h"
#include "classic/btstack_sbc.h"
#include <string.h>

/*
 * BT360 Bluetooth Audio A2DP Source + AVRCP Absolute Volume + SBC + Xbox 360 Kernel MEC PCM Capture
 * - 100% static memory (ZERO malloc/free)
 * - ZERO CRT in kernel MEC audio callback!
 * - Dynamic SBC bitpool: up to 51 (~319 kbps) when audio-only, 38 (~267 kbps) when BT gamepads active
 *   so CSR8510 (ACL 640 B x 4) never starves simultaneous Bluetooth gamepads.
 * - AVRCP Controller + Target syncs volume both ways (headphone buttons <-> Xbox hotkeys).
 * - Persists volume & mute state to /Hdd1/bt360_vol.bin.
 * - Verified Xbox 360 kernel MEC exports (xboxkrnl.exe 2.0.17559.0):
 *     Ord 800: XAudioRegisterRenderDriverMECClient(pDesc, phClient)
 *     Ord 801: XAudioUnregisterRenderDriverMECClient(hClient)
 *     Ord 802: XAudioCaptureRenderDriverFrame(hClient, pBuffer) -> 1536 float32 (6ch planar x 256 @ 48kHz)
 */

#define BT_AUDIO_MIN_BITPOOL        32u
#define BT_AUDIO_MAX_BITPOOL_COEX   38u /* 48kHz Joint Stereo = 89 B/frame (~267 kbps) -> 7 frames = 624 B (53.6 pkt/s) */
#define BT_AUDIO_MAX_BITPOOL_SOLO   53u /* 48kHz Joint Stereo = 119 B/frame (~357 kbps, A2DP spec max, 5 frames = 596 B) */
#define BT_AUDIO_CAP_MAX_BITPOOL    53u /* Advertise full SBC spec range for Apple H1 (Beats/AirPods) & Buds */
#define BT_AUDIO_VOL_PATH           "\\Device\\Harddisk0\\Partition1\\bt360_vol.bin"
#define BT_AUDIO_VOL_MAGIC          0x564F4C33u /* "VOL3" */
#define BT_AUDIO_MAX_RTP_PAYLOAD   663u /* Full 2-DH5 L2CAP MTU (675) - RTP (12) = 663 B (auto-clamps to 624 on REV_2520) */
#define BT_AUDIO_PCM_RING_FRAMES   4096u /* Power of 2: ~85.3 ms stereo ring buffer at 48 kHz */
#define BT_AUDIO_PCM_RING_MASK     (BT_AUDIO_PCM_RING_FRAMES - 1u)
#define BT_AUDIO_PREBUFFER_FRAMES  1024u /* ~21.3 ms low-latency cushion before draining */
#define BT_AUDIO_TRIM_THRESHOLD    3328u /* ~69.3 ms ceiling before gentle latency trim */
#define BT_AUDIO_TRIM_TARGET       1536u /* ~32.0 ms gentle trim target (avoids violent 40ms jumps!) */
#define BT_AUDIO_MEC_CHANNELS      6u
#define BT_AUDIO_MEC_SAMPLES       256u
#define BT_AUDIO_MEC_FLOATS        (BT_AUDIO_MEC_CHANNELS * BT_AUDIO_MEC_SAMPLES) /* 1536 */

/* Kernel MEC client descriptor (verified in xboxkrnld.exe 8015D3C8: +0x00=pCallback, +0x04=pContext) */
typedef VOID (*PFN_XAUDIO_MEC_CALLBACK)(PVOID pContext);
typedef struct _XAUDIO_MEC_CLIENT_DESC {
    PFN_XAUDIO_MEC_CALLBACK pCallback;
    PVOID                   pContext;
} XAUDIO_MEC_CLIENT_DESC;

typedef NTSTATUS (*FN_MEC_REGISTER)(const XAUDIO_MEC_CLIENT_DESC* pDesc, PHANDLE phClient);
typedef NTSTATUS (*FN_MEC_UNREGISTER)(HANDLE hClient);
typedef NTSTATUS (*FN_MEC_CAPTURE)(HANDLE hClient, PVOID pBuffer);

/* Static SDP records & full-spec A2DP SBC capabilities (maximizes compatibility with Apple H1 Beats/AirPods & Samsung Buds) */
static uint8_t g_a2dpSdpRecord[160];
static uint8_t g_avrcpCtrlSdpRecord[160];
static uint8_t g_avrcpTargetSdpRecord[160];
static const uint8_t g_sbcCapabilities[4] = {
    (uint8_t)((AVDTP_SBC_48000 << 4) | (AVDTP_SBC_44100 << 4) |
              AVDTP_SBC_JOINT_STEREO | AVDTP_SBC_STEREO | AVDTP_SBC_DUAL_CHANNEL | AVDTP_SBC_MONO),
    (uint8_t)((AVDTP_SBC_BLOCK_LENGTH_16 << 4) | (AVDTP_SBC_BLOCK_LENGTH_12 << 4) |
              (AVDTP_SBC_BLOCK_LENGTH_8 << 4)  | (AVDTP_SBC_BLOCK_LENGTH_4 << 4)  |
              (AVDTP_SBC_SUBBANDS_8 << 2)      | (AVDTP_SBC_SUBBANDS_4 << 2)      |
              AVDTP_SBC_ALLOCATION_METHOD_LOUDNESS | AVDTP_SBC_ALLOCATION_METHOD_SNR),
    2u,
    (uint8_t)BT_AUDIO_CAP_MAX_BITPOOL
};
static uint8_t g_sbcConfigBuf[4];

/* Static SBC encoder & media packet buffers */
static btstack_sbc_encoder_state_t g_sbcEncoderState;
static int16_t  g_sbcPcmIn[128 * 2];
static uint8_t  g_sbcMediaPayload[1 + BT_AUDIO_MAX_RTP_PAYLOAD];

/* Lock-free SPSC stereo PCM ring buffer (MEC thread produces, Core 2 BT worker consumes) */
static int16_t           g_pcmRing[BT_AUDIO_PCM_RING_FRAMES * 2u];
static volatile uint32_t g_pcmWriteIdx = 0;
static volatile uint32_t g_pcmReadIdx  = 0;

/* 128-byte aligned kernel MEC capture buffer (required by lvx128/stvx128 in XAudioCaptureRenderDriverFrame!) */
__declspec(align(128)) static float g_mecFrame[BT_AUDIO_MEC_FLOATS];

/* One-time non-silent MEC sample snapshot for diagnostic verification (planar vs interleaved) */
static float          g_mecDiagSnap[16];
static volatile ULONG g_mecDiagState = 0; /* 0=armed, 1=captured, 2=logged */

/* Kernel MEC function pointers & handle */
static FN_MEC_REGISTER   g_fnMecRegister   = NULL;
static FN_MEC_UNREGISTER g_fnMecUnregister = NULL;
static FN_MEC_CAPTURE    g_fnMecCapture    = NULL;
static HANDLE            g_mecHandle       = NULL;
static volatile BOOL     g_mecActive       = FALSE;
static volatile uint32_t g_mecCallbacks    = 0;

/* A2DP / Stream runtime state */
static BOOL     g_audioInited      = FALSE;
static BOOL     g_btStackReady     = FALSE;
static uint8_t  g_localSeid        = 0;
static uint16_t g_a2dpCid          = 0;
static volatile uint8_t g_audioState = BT360_AUDIO_STATE_IDLE;
static uint8_t  g_remoteAddr[6];
static char     g_remoteName[BT360_IPC_NAME_LEN];

static uint16_t g_sampleRate       = 48000u;
static uint8_t  g_bitpool          = 35u;
static uint16_t g_numAudioFrames   = 128u; /* Samples per channel per SBC frame */
static uint16_t g_sbcFrameBytes    = 89u;
static uint16_t g_maxMediaPayload  = BT_AUDIO_MAX_RTP_PAYLOAD;
static uint32_t g_rtpTimestamp     = 0;
static uint32_t g_framesSent       = 0;
static BOOL     g_canSendPending   = FALSE;
static DWORD    g_lastPaceTick     = 0;
static uint32_t g_frameAccum       = 0; /* Fixed-point sample budget accumulator */
static uint32_t g_resamplePos      = 0; /* 16.16 fixed-point resampler position for 48k -> 44.1k */
static DWORD    g_lastMecCheckTick = 0;
static uint32_t g_lastMecCount     = 0;
static DWORD    g_mecResumeAtTick  = 0;
static BOOL     g_pcmPrimed        = FALSE;
static uint32_t g_audioDrops       = 0;
static uint32_t g_audioUnderruns   = 0;
static DWORD    g_lastStatsTick    = 0;
static uint32_t g_statsLoopTicks   = 0;
static uint32_t g_statsPrevSent    = 0;
static uint32_t g_statsPrevMec     = 0;
static uint32_t g_statsPrevDrops   = 0;
static DWORD    g_lastPktTick      = 0;
/* Encoder setup kept for sbc_set_bitpool (adaptive bitpool) */
static uint8_t  g_sbcBlocks        = 16u;
static uint8_t  g_sbcSubbands      = 8u;
static btstack_sbc_allocation_method_t g_sbcAlloc = SBC_ALLOCATION_METHOD_LOUDNESS;
static btstack_sbc_channel_mode_t      g_sbcChMode = SBC_CHANNEL_MODE_JOINT_STEREO;
static uint8_t  g_bitpoolTop       = 35u; /* what was negotiated/chosen at configure */
static uint8_t  g_bitpoolFloor     = 24u; /* lowest adaptive step (or the sink's min if higher) */
static DWORD    g_lastDropTick     = 0u;
static uint8_t  g_linkTuneStep     = 0u; /* 1: send the supervision timeout, 0: done */
static DWORD    g_lastBitpoolChange = 0u;

/* User controls (thread-safe via volatile / spinlock) */
static ULONG            g_audioLock       = 0;
static volatile DWORD   g_volume          = 80u;
static volatile BOOL    g_muted           = FALSE;
static volatile BOOL    g_captureEnabled  = TRUE;
static volatile BOOL    g_volDirty        = FALSE;
static volatile DWORD   g_volDirtyTick    = 0;

/* AVRCP Absolute Volume & Passthrough state (strictly on Core 2 BTstack worker thread!) */
static uint16_t         g_avrcpCid              = 0;
static BOOL             g_avrcpConnected        = FALSE;
static BOOL             g_avrcpReady            = FALSE;
static DWORD            g_avrcpReadyFallback    = 0;
static volatile BOOL    g_avrcpAbsVolActive     = FALSE;
static volatile BOOL    g_avrcpVolPush          = FALSE;
static DWORD            g_avrcpVolRetryAt       = 0;
static uint8_t          g_avrcpVolRetries       = 0;
static DWORD            g_avrcpLastPushTick     = 0;
static uint8_t          g_avrcpLastPushedAbs    = 0xFFu;

/* Active Classic ACL handle & CONNECTED-state watchdog (fixes status=0x09 & status=0x67 hangs) */
static hci_con_handle_t g_audioConHandle        = HCI_CON_HANDLE_INVALID;
static DWORD            g_connectedSinceTick    = 0;
static DWORD            g_avrcpConnectAt        = 0;
static volatile uint32_t g_wakeNeededSamples    = 896u;

/* Pending clean audio device switch queue (disconnect old -> wait SDP ready -> connect new!) */
static BOOL             g_pendingSwitch   = FALSE;
static hci_con_handle_t g_switchOldHandle = HCI_CON_HANDLE_INVALID; /* old ACL must be gone before paging the new device */
static uint8_t          g_pendingAddr[6];
static char             g_pendingName[BT360_IPC_NAME_LEN];
static DWORD            g_pendingDeadline = 0;
static DWORD            g_pendingEarliest = 0;

/* Perceptual Q15 volume curve (~v^2.2) used ONLY when headphone does NOT support AVRCP Absolute Volume */
static const uint16_t g_volGainQ15[101] = {
        0,     1,     6,    15,    28,    45,    67,    94,   126,   164,
      207,   255,   310,   370,   436,   508,   587,   672,   763,   861,
      966,  1077,  1196,  1321,  1453,  1593,  1740,  1894,  2056,  2225,
     2402,  2586,  2779,  2979,  3187,  3403,  3627,  3860,  4100,  4349,
     4606,  4872,  5146,  5428,  5719,  6019,  6327,  6645,  6971,  7306,
     7650,  8003,  8365,  8736,  9117,  9506,  9905, 10314, 10732, 11159,
    11596, 12042, 12498, 12963, 13438, 13923, 14417, 14922, 15436, 15960,
    16494, 17038, 17592, 18156, 18730, 19314, 19908, 20512, 21127, 21752,
    22387, 23033, 23689, 24355, 25032, 25720, 26418, 27126, 27846, 28576,
    29316, 30068, 30830, 31603, 32387, 32768, 32768, 32768, 32768, 32768,
    32768
};

static BOOL start_a2dp_connect_now(const uint8_t bdAddr[6], const char* optionalName);

typedef struct _BT_AUDIO_VOL_FILE {
    uint32_t magic;
    uint8_t  volume;
    uint8_t  muted;
    uint16_t reserved;
} BT_AUDIO_VOL_FILE;

static uint8_t pct_to_avrcp_vol(DWORD pct) {
    uint32_t v;
    if (pct == 0u) return 0u;
    if (pct > 100u) pct = 100u;
    v = (pct * 127u + 50u) / 100u;
    if (v == 0u) v = 1u; /* Never send 0 for non-zero volume (avoids Apple/BTstack mute trap) */
    if (v > 127u) v = 127u;
    return (uint8_t)v;
}

static DWORD avrcp_vol_to_pct(uint8_t avrcpVol) {
    DWORD pct;
    if (avrcpVol >= 127u) return 100u;
    pct = ((DWORD)avrcpVol * 100u + 63u) / 127u;
    if (pct > 100u) pct = 100u;
    return pct;
}

static VOID audio_vol_load(VOID) {
    ANSI_STRING       pathStr;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK   iosb;
    HANDLE            hFile = NULL;
    NTSTATUS          st;

    pathStr.Length        = (USHORT)strlen(BT_AUDIO_VOL_PATH);
    pathStr.MaximumLength = (USHORT)(pathStr.Length + 1u);
    pathStr.Buffer        = (PCHAR)BT_AUDIO_VOL_PATH;
    oa.RootDirectory      = NULL;
    oa.ObjectName         = &pathStr;
    oa.Attributes         = OBJ_CASE_INSENSITIVE;

    st = NtCreateFile(
        &hFile,
        GENERIC_READ | SYNCHRONIZE,
        &oa,
        &iosb,
        NULL,
        FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ,
        FILE_OPEN,
        FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE
    );
    if (NT_SUCCESS(st) && hFile != NULL) {
        BT_AUDIO_VOL_FILE vf;
        memset(&vf, 0, sizeof(vf));
        st = NtReadFile(hFile, NULL, NULL, NULL, &iosb, &vf, (ULONG)sizeof(vf), NULL);
        NtClose(hFile);
        if (NT_SUCCESS(st) && iosb.Information == sizeof(vf) && vf.magic == BT_AUDIO_VOL_MAGIC && vf.volume <= 100u) {
            g_volume = (DWORD)vf.volume;
            g_muted  = vf.muted ? TRUE : FALSE;
            BtLog_Printf("AUDIO VOL: Cargado volumen guardado %lu%% (mute=%d) desde /Hdd1/bt360_vol.bin.",
                         (unsigned long)g_volume, (int)g_muted);
        }
    }
}

static VOID audio_vol_save(VOID) {
    ANSI_STRING       pathStr;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK   iosb;
    HANDLE            hFile = NULL;
    NTSTATUS          st;
    BT_AUDIO_VOL_FILE vf;

    memset(&vf, 0, sizeof(vf));
    vf.magic  = BT_AUDIO_VOL_MAGIC;
    vf.volume = (uint8_t)((g_volume <= 100u) ? g_volume : 100u);
    vf.muted  = g_muted ? 1u : 0u;

    pathStr.Length        = (USHORT)strlen(BT_AUDIO_VOL_PATH);
    pathStr.MaximumLength = (USHORT)(pathStr.Length + 1u);
    pathStr.Buffer        = (PCHAR)BT_AUDIO_VOL_PATH;
    oa.RootDirectory      = NULL;
    oa.ObjectName         = &pathStr;
    oa.Attributes         = OBJ_CASE_INSENSITIVE;

    st = NtCreateFile(
        &hFile,
        GENERIC_WRITE | SYNCHRONIZE,
        &oa,
        &iosb,
        NULL,
        FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ,
        FILE_OVERWRITE_IF,
        FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE | FILE_WRITE_THROUGH
    );
    if (NT_SUCCESS(st) && hFile != NULL) {
        NtWriteFile(hFile, NULL, NULL, NULL, &iosb, &vf, (ULONG)sizeof(vf), NULL);
        NtClose(hFile);
    }
}

/* Test jingle request/state (set from any thread, played by the BT worker) */
static volatile BOOL     g_testToneActive    = FALSE;

static const int16_t g_sineLut64[64] = {
        0,  1606,  3196,  4756,  6270,  7723,  9102, 10394,
    11585, 12665, 13623, 14449, 15137, 15679, 16069, 16305,
    16384, 16305, 16069, 15679, 15137, 14449, 13623, 12665,
    11585, 10394,  9102,  7723,  6270,  4756,  3196,  1606,
        0, -1606, -3196, -4756, -6270, -7723, -9102,-10394,
   -11585,-12665,-13623,-14449,-15137,-15679,-16069,-16305,
   -16384,-16305,-16069,-15679,-15137,-14449,-13623,-12665,
   -11585,-10394, -9102, -7723, -6270, -4756, -3196, -1606
};

/* --- Tiny integer synth (ZERO CRT): volume "tick" + test jingle, mixed into the outgoing PCM --- */
#define BT_SYNTH_VOICES   4u
#define BT_SYNTH_ATTACK   96u   /* 2 ms attack ramp (no click on note-on) */
#define BT_JINGLE_END_MS  1900u

typedef struct _BT_SYNTH_VOICE {
    uint32_t phase;      /* 16.16 index into g_sineLut64 */
    uint32_t step;
    uint32_t amp;        /* Q16 peak amplitude, 0 = silent */
    uint32_t age;        /* samples since note-on */
    uint32_t panL;       /* Q15 */
    uint32_t panR;       /* Q15 */
    uint8_t  decayShift; /* per-sample exponential decay: amp -= amp >> decayShift */
} BT_SYNTH_VOICE;

typedef struct _BT_JINGLE_NOTE {
    uint16_t freqHz;
    uint16_t startMs;
    uint8_t  decayShift;
    uint8_t  pan;        /* 0 = left, 1 = right, 2 = center */
} BT_JINGLE_NOTE;

/* C-major arpeggio alternating left/right (checks both channels), then a centered G5+C6 chord */
static const BT_JINGLE_NOTE g_jingle[] = {
    {  523u,   0u, 12u, 0u },
    {  659u, 150u, 12u, 1u },
    {  784u, 300u, 12u, 0u },
    { 1047u, 450u, 12u, 1u },
    {  784u, 680u, 13u, 2u },
    { 1047u, 680u, 13u, 2u }
};
#define BT_JINGLE_NOTES ((uint32_t)(sizeof(g_jingle) / sizeof(g_jingle[0])))

static BT_SYNTH_VOICE    g_synth[BT_SYNTH_VOICES];
static volatile uint32_t g_tickRequest = 0; /* volume+1 requested by BtAudio_SetVolume (any thread) */
static volatile BOOL     g_jingleStart = FALSE;
static uint32_t          g_jinglePos   = 0; /* samples since jingle start */
static uint32_t          g_jingleNext  = 0; /* next g_jingle[] event */

static VOID synth_note_on(uint32_t freqHz, uint32_t peak, uint8_t decayShift, uint32_t panL, uint32_t panR) {
    uint32_t i;
    uint32_t best = 0;
    for (i = 1; i < BT_SYNTH_VOICES; i++) {
        if (g_synth[i].amp < g_synth[best].amp) best = i;
    }
    g_synth[best].phase      = 0u;
    g_synth[best].step       = ((freqHz << 16) / (uint32_t)g_sampleRate) * 64u;
    g_synth[best].amp        = peak << 16;
    g_synth[best].age        = 0u;
    g_synth[best].panL       = panL;
    g_synth[best].panR       = panR;
    g_synth[best].decayShift = decayShift;
}

static BOOL synth_busy(VOID) {
    uint32_t i;
    for (i = 0; i < BT_SYNTH_VOICES; i++) {
        if (g_synth[i].amp != 0u) return TRUE;
    }
    return FALSE;
}

/* Adds active voices (scaled by the user's volume gain) on top of dst, with int16 saturation */
static VOID synth_mix(int16_t* dst, uint16_t numFrames, uint32_t gainQ15) {
    uint32_t req = g_tickRequest;
    uint16_t n;
    uint32_t v;

    if (req != 0u) {
        g_tickRequest = 0u;
        /* Pitch rises with the new level: 0% -> 520 Hz, 100% -> 1420 Hz, ~21 ms decay */
        synth_note_on(520u + (req - 1u) * 9u, 6500u, 10u, 26000u, 26000u);
    }
    if (g_jingleStart) {
        g_jingleStart = FALSE;
        g_jinglePos   = 0u;
        g_jingleNext  = 0u;
    }
    if (g_testToneActive) {
        while (g_jingleNext < BT_JINGLE_NOTES &&
               g_jinglePos * 1000u >= (uint32_t)g_jingle[g_jingleNext].startMs * (uint32_t)g_sampleRate) {
            const BT_JINGLE_NOTE* nt = &g_jingle[g_jingleNext];
            uint32_t pl = (nt->pan == 1u) ? 11000u : ((nt->pan == 0u) ? 31000u : 24000u);
            uint32_t pr = (nt->pan == 0u) ? 11000u : ((nt->pan == 1u) ? 31000u : 24000u);
            synth_note_on(nt->freqHz, 9000u, nt->decayShift, pl, pr);
            g_jingleNext++;
        }
        g_jinglePos += numFrames;
        if (g_jinglePos * 1000u >= BT_JINGLE_END_MS * (uint32_t)g_sampleRate && !synth_busy()) {
            g_testToneActive = FALSE;
        }
    }
    if (!synth_busy() || gainQ15 == 0u) {
        return;
    }

    for (n = 0; n < numFrames; n++) {
        int32_t l = 0;
        int32_t r = 0;
        for (v = 0; v < BT_SYNTH_VOICES; v++) {
            BT_SYNTH_VOICE* sv = &g_synth[v];
            uint32_t idx;
            uint32_t frac;
            int32_t  s0;
            int32_t  s;
            if (sv->amp == 0u) continue;
            idx  = (sv->phase >> 16) & 63u;
            frac = sv->phase & 0xFFFFu;
            s0   = g_sineLut64[idx];
            s    = s0 + (((int32_t)g_sineLut64[(idx + 1u) & 63u] - s0) * (int32_t)frac >> 16);
            s   += ((int32_t)g_sineLut64[(idx * 2u) & 63u] * 5) >> 4; /* soft 2nd harmonic -> bell/piano timbre */
            s    = (s * (int32_t)(sv->amp >> 16)) >> 14;
            if (sv->age < BT_SYNTH_ATTACK) {
                s = (s * (int32_t)sv->age) / (int32_t)BT_SYNTH_ATTACK;
            }
            l += (s * (int32_t)sv->panL) >> 15;
            r += (s * (int32_t)sv->panR) >> 15;
            sv->phase += sv->step;
            sv->age++;
            sv->amp -= sv->amp >> sv->decayShift;
            if (sv->amp < (16u << 16)) sv->amp = 0u;
        }
        l = ((l >> 1) * (int32_t)gainQ15) >> 14;
        r = ((r >> 1) * (int32_t)gainQ15) >> 14;
        l += dst[n * 2u];
        r += dst[n * 2u + 1u];
        if (l > 32767) l = 32767;
        if (l < -32768) l = -32768;
        if (r > 32767) r = 32767;
        if (r < -32768) r = -32768;
        dst[n * 2u]      = (int16_t)l;
        dst[n * 2u + 1u] = (int16_t)r;
    }
}

/* --- Kernel MEC Audio Capture Callback (runs on XAudio Render Driver thread: ZERO CRT, ZERO locks!) --- */
/* Soft-knee rational limiter above 0.85f: exact unity gain below -1.4 dBFS, smooth asymptote to +-1.0 (zero harsh clipping!) */
static __inline int16_t float_to_pcm16(float x) {
    int32_t v;
    if (x > 0.85f) {
        float d = x - 0.85f;
        x = 0.85f + (0.15f * d) / (0.15f + d);
    } else if (x < -0.85f) {
        float d = -x - 0.85f;
        x = -(0.85f + (0.15f * d) / (0.15f + d));
    }
    v = (int32_t)(x * 32767.0f + ((x >= 0.0f) ? 0.5f : -0.5f));
    if (v > 32767)  v = 32767;
    if (v < -32768) v = -32768;
    return (int16_t)v;
}

/* Slot where the render driver keeps the frame it is mixing (found by find_mix_frame_slot) */
static PVOID* volatile g_mixFrameSlot  = NULL;
static volatile BOOL   g_tvMuteEnabled = TRUE;  /* off if Hdd1:\bt360_notvmute.txt exists (A/B tests) */
static volatile BOOL   g_tvMuteHold    = FALSE; /* set by the BT worker when no packet left for 1 s */
static volatile uint32_t g_tvMuteFrames = 0u;

static VOID MecAudioCallback(PVOID pContext) {
    uint32_t i;
    uint32_t wIdx;
    uint32_t rIdx;
    uint32_t freeFrames;
    (void)pContext;

    if (!g_mecActive || g_mecHandle == NULL || g_fnMecCapture == NULL) {
        return;
    }

    if (!NT_SUCCESS(g_fnMecCapture(g_mecHandle, g_mecFrame))) {
        return;
    }

    g_mecCallbacks++;

    /* Only enqueue PCM when A2DP is actively streaming and user capture is enabled */
    if (g_audioState != BT360_AUDIO_STATE_STREAMING || !g_captureEnabled) {
        return;
    }

    /* TV mute: MEC clients run before the render loop commits this same frame to HDMI/analog,
     * so clearing it after our copy silences the TV while the headphones keep the audio. */
    if (g_tvMuteEnabled && !g_tvMuteHold && g_mixFrameSlot != NULL) {
        volatile ULONGLONG* f = (volatile ULONGLONG*)(*g_mixFrameSlot);
        if (f != NULL) {
            for (i = 0; i < (BT_AUDIO_MEC_FLOATS * sizeof(float)) / sizeof(ULONGLONG); i++) f[i] = 0u;
            g_tvMuteFrames++;
        }
    }

    wIdx = g_pcmWriteIdx;
    rIdx = g_pcmReadIdx;
    freeFrames = BT_AUDIO_PCM_RING_FRAMES - (wIdx - rIdx);
    if (freeFrames < BT_AUDIO_MEC_SAMPLES) {
        return; /* Drop oldest quantum cleanly rather than blocking XAudio render thread */
    }

    /* One-time diagnostic snapshot of first non-silent MEC frame (zero overhead after first capture) */
    if (g_mecDiagState == 0u) {
        float peak = 0.0f;
        for (i = 0; i < 64u; i++) {
            float v = g_mecFrame[i];
            if (v < 0.0f) v = -v;
            if (v > peak) peak = v;
        }
        if (peak > 0.01f) {
            for (i = 0; i < 8u; i++) {
                g_mecDiagSnap[i]      = g_mecFrame[i];
                g_mecDiagSnap[8u + i] = g_mecFrame[BT_AUDIO_MEC_SAMPLES + i];
            }
            __lwsync();
            g_mecDiagState = 1u;
        }
    }

    /* Downmix Xbox 360 6-channel planar (FL, FR, C, LFE, BL, BR) -> interleaved stereo int16_t (ITU-R BS.775-3 unity + soft limiter) */
    for (i = 0; i < BT_AUDIO_MEC_SAMPLES; i++) {
        float fl  = g_mecFrame[0u * BT_AUDIO_MEC_SAMPLES + i];
        float fr  = g_mecFrame[1u * BT_AUDIO_MEC_SAMPLES + i];
        float c   = g_mecFrame[2u * BT_AUDIO_MEC_SAMPLES + i];
        float lfe = g_mecFrame[3u * BT_AUDIO_MEC_SAMPLES + i];
        float bl  = g_mecFrame[4u * BT_AUDIO_MEC_SAMPLES + i];
        float br  = g_mecFrame[5u * BT_AUDIO_MEC_SAMPLES + i];

        float l = fl + 0.7071f * c + 0.25f * lfe + 0.65f * bl;
        float r = fr + 0.7071f * c + 0.25f * lfe + 0.65f * br;

        uint32_t slot = (wIdx + i) & BT_AUDIO_PCM_RING_MASK;
        g_pcmRing[slot * 2u]      = float_to_pcm16(l);
        g_pcmRing[slot * 2u + 1u] = float_to_pcm16(r);
    }

    /* Xenon PPC weakly-ordered memory barrier: ensure all PCM writes land before advancing write index */
    __lwsync();
    wIdx += BT_AUDIO_MEC_SAMPLES;
    g_pcmWriteIdx = wIdx;
    if ((wIdx - rIdx) >= g_wakeNeededSamples) {
        BtWorker_Wake();
    }
}

/* TV mute is done in MecAudioCallback by clearing the mix frame: HalSetAudioEnable (ord 42) was tried
 * first and HDMI kept playing (console test 2026-12-03). */
static VOID mec_start_if_needed(VOID) {
    XAUDIO_MEC_CLIENT_DESC desc;
    NTSTATUS st;

    if (g_mecActive || !g_captureEnabled) return;
    if (g_fnMecRegister == NULL || g_fnMecCapture == NULL) return;

    desc.pCallback = MecAudioCallback;
    desc.pContext  = NULL;
    g_mecHandle    = NULL;

    st = g_fnMecRegister(&desc, &g_mecHandle);
    if (NT_SUCCESS(st) && g_mecHandle != NULL) {
        g_mecActive = TRUE;
        BtLog_Printf("AUDIO MEC: Cliente MEC registrado en xboxkrnl (handle=%p, 48kHz 5.1->stereo).", g_mecHandle);
    } else {
        BtLog_Printf("AUDIO MEC WARN: XAudioRegisterRenderDriverMECClient fallo (st=0x%08lX).", (unsigned long)st);
    }
}

static VOID mec_stop_if_active(VOID) {
    HANDLE h = g_mecHandle;
    if (!g_mecActive && h == NULL) return;
    g_mecActive = FALSE;
    g_mecHandle = NULL;
    if (h != NULL && g_fnMecUnregister != NULL) {
        g_fnMecUnregister(h);
        BtLog_Printf("AUDIO MEC: Cliente MEC desregistrado.");
    }
}

/* The music player's songs, at the headset volume times the music volume */
static VOID mix_music(int16_t* dstStereo, uint16_t numFrames, uint32_t gainQ15) {
    BtMusic_Mix(dstStereo, numFrames, (gainQ15 * (uint32_t)g_volGainQ15[BtMusic_GetVolume()]) >> 15);
}

/* Fill numFrames stereo int16_t samples from test tone or MEC ring buffer, then apply PCM volume & Mute */
static VOID fill_pcm_frame(int16_t* dstStereo, uint16_t numFrames) {
    uint16_t i;
    DWORD    vol       = g_volume;
    BOOL     mut       = g_muted;
    /* When headphone controls hardware DAC volume via AVRCP Absolute Volume, keep PCM at 100% unity gain
     * (ZERO double attenuation, full 16-bit SNR into SBC!). Otherwise apply perceptual Q15 curve. */
    BOOL     hwAbsVol  = g_avrcpAbsVolActive;
    uint32_t gainQ15   = 32768u;
    uint32_t gameQ15;  /* the console's audio: headset volume x game volume */

    if (vol > 100u) vol = 100u;
    if (mut || vol == 0u) {
        gainQ15 = 0u;
    } else if (!hwAbsVol && vol < 100u) {
        gainQ15 = (uint32_t)g_volGainQ15[vol];
    }
    gameQ15 = (gainQ15 * (uint32_t)g_volGainQ15[BtMusic_GetGameVolume()]) >> 15;

    /* Test jingle replaces game audio while it plays; otherwise synth voices (volume tick) mix on top */
    if (g_testToneActive || !g_captureEnabled || !g_mecActive) {
        memset(dstStereo, 0, (size_t)numFrames * 4u);
        if (!g_testToneActive) mix_music(dstStereo, numFrames, gainQ15);
        synth_mix(dstStereo, numFrames, gainQ15);
        return;
    }

    {
        uint32_t wIdx = g_pcmWriteIdx;
        uint32_t rIdx = g_pcmReadIdx;
        uint32_t avail;
        __lwsync(); /* Ensure Core 2 sees all PCM samples written before wIdx */
        avail = wIdx - rIdx;

        if (g_sampleRate == 48000u) {
            for (i = 0; i < numFrames; i++) {
                int16_t l = 0, r = 0;
                if (avail > 0u) {
                    uint32_t slot = rIdx & BT_AUDIO_PCM_RING_MASK;
                    l = g_pcmRing[slot * 2u];
                    r = g_pcmRing[slot * 2u + 1u];
                    rIdx++;
                    avail--;
                } else {
                    g_audioUnderruns++;
                }
                if (gameQ15 == 0u) {
                    l = 0;
                    r = 0;
                } else if (gameQ15 < 32768u) {
                    l = (int16_t)(((int32_t)l * (int32_t)gameQ15) >> 15);
                    r = (int16_t)(((int32_t)r * (int32_t)gameQ15) >> 15);
                }
                dstStereo[i * 2u]      = l;
                dstStereo[i * 2u + 1u] = r;
            }
            g_pcmReadIdx = rIdx;
        } else {
            /* 48000 Hz -> 44100 Hz linear-interpolated 16.16 fixed-point resampler (step = 71331) */
            const uint32_t step = 71331u;
            for (i = 0; i < numFrames; i++) {
                int16_t  l = 0, r = 0;
                uint32_t adv = g_resamplePos >> 16;
                uint32_t frac;
                if (adv > 0u) {
                    if (adv > avail) adv = avail;
                    rIdx  += adv;
                    avail -= adv;
                    g_resamplePos &= 0xFFFFu;
                }
                frac = g_resamplePos & 0xFFFFu;
                if (avail >= 2u) {
                    uint32_t s0 = rIdx & BT_AUDIO_PCM_RING_MASK;
                    uint32_t s1 = (rIdx + 1u) & BT_AUDIO_PCM_RING_MASK;
                    int32_t  l0 = g_pcmRing[s0 * 2u];
                    int32_t  r0 = g_pcmRing[s0 * 2u + 1u];
                    int32_t  l1 = g_pcmRing[s1 * 2u];
                    int32_t  r1 = g_pcmRing[s1 * 2u + 1u];
                    l = (int16_t)(l0 + (((l1 - l0) * (int32_t)frac) >> 16));
                    r = (int16_t)(r0 + (((r1 - r0) * (int32_t)frac) >> 16));
                } else if (avail == 1u) {
                    uint32_t s0 = rIdx & BT_AUDIO_PCM_RING_MASK;
                    l = g_pcmRing[s0 * 2u];
                    r = g_pcmRing[s0 * 2u + 1u];
                } else {
                    g_audioUnderruns++;
                }
                g_resamplePos += step;
                if (gameQ15 == 0u) {
                    l = 0;
                    r = 0;
                } else if (gameQ15 < 32768u) {
                    l = (int16_t)(((int32_t)l * (int32_t)gameQ15) >> 15);
                    r = (int16_t)(((int32_t)r * (int32_t)gameQ15) >> 15);
                }
                dstStereo[i * 2u]      = l;
                dstStereo[i * 2u + 1u] = r;
            }
            g_pcmReadIdx = rIdx;
        }
    }
    mix_music(dstStereo, numFrames, gainQ15);
    synth_mix(dstStereo, numFrames, gainQ15);
}

static uint8_t calc_frames_per_packet(VOID) {
    uint16_t maxPayload = g_maxMediaPayload;
    uint16_t frameBytes = g_sbcFrameBytes;
    /* As many SBC frames as fit (header holds 4 bits -> max 15): a weak link is limited in packets/s, not
     * bytes, so the adaptive bitpool only helps if a smaller frame means fewer packets. At bitpool 37
     * (87 B) this is 7 frames/53.6 pkt/s as before; at 24 (61 B) 10 frames/37.5 pkt/s. */
    uint8_t  n = 15u;
    if (maxPayload > BT_AUDIO_MAX_RTP_PAYLOAD) maxPayload = BT_AUDIO_MAX_RTP_PAYLOAD;
    if (frameBytes == 0u) frameBytes = 89u;
    while (n > 1u && (uint16_t)(1u + (uint16_t)n * frameBytes) > maxPayload) {
        n--;
    }
    return n;
}

static VOID send_a2dp_sbc_packet(VOID) {
    uint16_t maxPayload = g_maxMediaPayload;
    uint16_t offset = 1u; /* Byte 0 = SBC media payload header (number of frames) */
    uint8_t  numFramesPacked = 0;
    uint8_t  maxFramesPerPkt = calc_frames_per_packet();

    if (g_audioState != BT360_AUDIO_STATE_STREAMING || g_a2dpCid == 0u) {
        return;
    }

    if (maxPayload > BT_AUDIO_MAX_RTP_PAYLOAD) {
        maxPayload = BT_AUDIO_MAX_RTP_PAYLOAD;
    }
    if (g_numAudioFrames == 0u || g_numAudioFrames > 128u) {
        g_numAudioFrames = 128u;
    }
    if (g_sbcFrameBytes == 0u) {
        g_sbcFrameBytes = 96u;
    }

    while (numFramesPacked < maxFramesPerPkt &&
           (uint16_t)(offset + g_sbcFrameBytes) <= maxPayload) {
        uint16_t encodedLen;
        fill_pcm_frame(g_sbcPcmIn, g_numAudioFrames);
        btstack_sbc_encoder_process_data(g_sbcPcmIn);
        encodedLen = btstack_sbc_encoder_sbc_buffer_length();
        if (encodedLen == 0u || (uint16_t)(offset + encodedLen) > (uint16_t)sizeof(g_sbcMediaPayload)) {
            break;
        }
        g_sbcFrameBytes = encodedLen;
        memcpy(&g_sbcMediaPayload[offset], btstack_sbc_encoder_sbc_buffer(), encodedLen);
        offset = (uint16_t)(offset + encodedLen);
        numFramesPacked++;
    }

    if (numFramesPacked == 0u) {
        return;
    }

    g_sbcMediaPayload[0] = (uint8_t)(numFramesPacked & 0x0Fu);
    a2dp_source_stream_send_media_payload_rtp(
        g_a2dpCid,
        g_localSeid,
        0u,
        g_rtpTimestamp,
        g_sbcMediaPayload,
        offset
    );

    g_rtpTimestamp += (uint32_t)numFramesPacked * (uint32_t)g_numAudioFrames;
    g_framesSent++;
    g_lastPktTick = GetTickCount();
}

/* Adaptive SBC bitpool: SBC frames carry their own bitpool, so the sink follows a change inside the
 * negotiated range without AVDTP reconfiguration. Lower it while the radio drops packets, raise it back
 * once clean (a weak/Wi-Fi-crowded link only moved ~40% of 268 pkts/5s at bitpool 37, 2026-12-03). */
static VOID sbc_set_bitpool(uint8_t bp) {
    if (bp == g_bitpool) return;
    g_bitpool = bp;
    btstack_sbc_encoder_init(&g_sbcEncoderState, SBC_MODE_STANDARD, (int)g_sbcBlocks, (int)g_sbcSubbands,
                             g_sbcAlloc, (int)g_sampleRate, (int)g_bitpool, g_sbcChMode);
    memset(g_sbcPcmIn, 0, sizeof(g_sbcPcmIn));
    btstack_sbc_encoder_process_data(g_sbcPcmIn); /* prime: sbc_buffer_length() then reports the new frame size */
    if (btstack_sbc_encoder_sbc_buffer_length() != 0u) g_sbcFrameBytes = btstack_sbc_encoder_sbc_buffer_length();
    /* no log line here: hundreds of changes per session filled the log ring; AUDIO STATS shows bp= */
}

/* PipeWire's rule (a2dp-codec-sbc.c): -2 per drop at most every 0.5 s, +1 after a clean stretch.
 * Called every pacing tick; dropped = this tick trimmed the ring. */
static VOID sbc_adapt_bitpool(BOOL dropped, DWORD now) {
    if (dropped) {
        g_lastDropTick = now;
        if (now - g_lastBitpoolChange >= 500u && g_bitpool > g_bitpoolFloor) {
            g_lastBitpoolChange = now;
            sbc_set_bitpool((g_bitpool >= g_bitpoolFloor + 2u) ? (uint8_t)(g_bitpool - 2u) : g_bitpoolFloor);
        }
    } else if (g_bitpool < g_bitpoolTop && now - g_lastDropTick >= 2000u && now - g_lastBitpoolChange >= 2000u) {
        g_lastBitpoolChange = now;
        sbc_set_bitpool((uint8_t)(g_bitpool + 1u));
    }
}

static btstack_sbc_channel_mode_t map_sbc_channel_mode(uint8_t avdtpChMode) {
    /*
     * CRITICAL: a2dp_subevent_signaling_media_codec_sbc_configuration_get_channel_mode()
     * returns avdtp_channel_mode_t (MONO=1, DUAL_CHANNEL=2, STEREO=3, JOINT_STEREO=4),
     * NOT the AVDTP_SBC_* capability bitmask (where DUAL_CHANNEL was 4)!
     */
    switch (avdtpChMode) {
        case AVDTP_CHANNEL_MODE_MONO:         return SBC_CHANNEL_MODE_MONO;
        case AVDTP_CHANNEL_MODE_DUAL_CHANNEL: return SBC_CHANNEL_MODE_DUAL_CHANNEL;
        case AVDTP_CHANNEL_MODE_STEREO:       return SBC_CHANNEL_MODE_STEREO;
        case AVDTP_CHANNEL_MODE_JOINT_STEREO:
        default:                              return SBC_CHANNEL_MODE_JOINT_STEREO;
    }
}

static void a2dp_source_packet_handler(uint8_t packet_type, uint16_t channel, uint8_t* packet, uint16_t size) {
    uint8_t subevent;
    (void)channel;
    (void)size;

    if (packet_type != HCI_EVENT_PACKET) return;
    if (hci_event_packet_get_type(packet) != HCI_EVENT_A2DP_META) return;

    subevent = hci_event_a2dp_meta_get_subevent_code(packet);

    switch (subevent) {
        case A2DP_SUBEVENT_SIGNALING_CONNECTION_ESTABLISHED: {
            uint8_t status = a2dp_subevent_signaling_connection_established_get_status(packet);
            uint16_t cid   = a2dp_subevent_signaling_connection_established_get_a2dp_cid(packet);
            uint8_t prevAddr[6];
            if (status != ERROR_CODE_SUCCESS) {
                BtLog_Printf("AUDIO A2DP: Conexion de senalizacion fallo (status=0x%02X)", (unsigned)status);
                g_audioState         = BT360_AUDIO_STATE_IDLE;
                g_a2dpCid            = 0;
                g_audioConHandle     = HCI_CON_HANDLE_INVALID;
                g_connectedSinceTick = 0;
                g_remoteName[0]      = '\0';
                if (g_pendingSwitch) {
                    g_pendingEarliest = GetTickCount() + 250u;
                }
                return;
            }
            {
                BOOL wasIncoming = (g_audioState == BT360_AUDIO_STATE_IDLE) ? TRUE : FALSE;
                memcpy(prevAddr, g_remoteAddr, 6u);
                g_a2dpCid            = cid;
                g_audioConHandle     = a2dp_subevent_signaling_connection_established_get_con_handle(packet);
                g_audioState         = BT360_AUDIO_STATE_CONNECTED;
                g_connectedSinceTick = GetTickCount();
                a2dp_subevent_signaling_connection_established_get_bd_addr(packet, g_remoteAddr);
                /* Always re-lookup name if incoming address differs from stale g_remoteAddr! */
                if (memcmp(prevAddr, g_remoteAddr, 6u) != 0 || g_remoteName[0] == '\0') {
                    g_remoteName[0] = '\0';
                    BtHost_LookupDeviceName(g_remoteAddr, g_remoteName, sizeof(g_remoteName));
                }
                BtLog_Printf("AUDIO A2DP: Senalizacion establecida cid=0x%04X handle=0x%04X (%s) con '%s' (%02X:%02X:%02X:%02X:%02X:%02X)",
                             (unsigned)cid, (unsigned)g_audioConHandle,
                             wasIncoming ? "ENTRANTE" : "SALIENTE",
                             g_remoteName[0] ? g_remoteName : "Audio BT",
                             g_remoteAddr[0], g_remoteAddr[1], g_remoteAddr[2],
                             g_remoteAddr[3], g_remoteAddr[4], g_remoteAddr[5]);

                /* Samsung Galaxy Buds quirk: when Buds initiate an incoming A2DP link without HFP,
                 * their firmware tears down L2CAP ~9s later. Immediately promote to an outgoing
                 * Xbox-initiated A2DP link (Master role) which stays rock-solid indefinitely! */
                if (wasIncoming && !g_pendingSwitch && g_remoteName[0] != '\0' &&
                    (strstr(g_remoteName, "Buds") != NULL || strstr(g_remoteName, "BUDS") != NULL ||
                     strstr(g_remoteName, "buds") != NULL)) {
                    DWORD now = GetTickCount();
                    BtLog_Printf("AUDIO A2DP: Buds entrante detectado -> promoviendo a conexion saliente estable...");
                    memcpy(g_pendingAddr, g_remoteAddr, 6u);
                    memcpy(g_pendingName, g_remoteName, sizeof(g_pendingName));
                    g_pendingSwitch   = TRUE;
                    g_pendingEarliest = now + 350u;
                    g_pendingDeadline = now + 6000u;
                    a2dp_source_disconnect(cid);
                    if (g_audioConHandle != HCI_CON_HANDLE_INVALID) {
                        gap_disconnect(g_audioConHandle);
                    }
                    break;
                }
            }
            break;
        }

        case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_SBC_CONFIGURATION: {
            uint16_t srate     = a2dp_subevent_signaling_media_codec_sbc_configuration_get_sampling_frequency(packet);
            uint8_t  chMode    = a2dp_subevent_signaling_media_codec_sbc_configuration_get_channel_mode(packet);
            uint8_t  blocks    = a2dp_subevent_signaling_media_codec_sbc_configuration_get_block_length(packet);
            uint8_t  subbands  = a2dp_subevent_signaling_media_codec_sbc_configuration_get_subbands(packet);
            uint8_t  alloc     = a2dp_subevent_signaling_media_codec_sbc_configuration_get_allocation_method(packet);
            uint8_t  minBp     = a2dp_subevent_signaling_media_codec_sbc_configuration_get_min_bitpool_value(packet);
            uint8_t  maxBp     = a2dp_subevent_signaling_media_codec_sbc_configuration_get_max_bitpool_value(packet);
            uint8_t  chosenBp  = maxBp;
            btstack_sbc_allocation_method_t sbcAlloc = (alloc == AVDTP_SBC_ALLOCATION_METHOD_SNR)
                                                        ? SBC_ALLOCATION_METHOD_SNR
                                                        : SBC_ALLOCATION_METHOD_LOUDNESS;

            /* Dynamic SBC bitpool: 38 (~267 kbps) when BT gamepads are active; up to 53 (~357 kbps hi-fi) when audio-only! */
            {
                uint8_t dynMaxBp = BtHost_HasConnectedBtPad()
                                     ? (uint8_t)BT_AUDIO_MAX_BITPOOL_COEX
                                     : (uint8_t)BT_AUDIO_MAX_BITPOOL_SOLO;
                if (chosenBp > dynMaxBp) chosenBp = dynMaxBp;
                if (chosenBp < BT_AUDIO_MIN_BITPOOL) chosenBp = (minBp > BT_AUDIO_MIN_BITPOOL) ? minBp : BT_AUDIO_MIN_BITPOOL;
                if (chosenBp > maxBp) chosenBp = maxBp;
                if (chosenBp < minBp) chosenBp = minBp;
            }

            g_sampleRate = (srate == 44100u || srate == 48000u) ? srate : 48000u;
            g_bitpool    = chosenBp;
            g_sbcBlocks    = blocks;
            g_sbcSubbands  = subbands;
            g_sbcAlloc     = sbcAlloc;
            g_sbcChMode    = map_sbc_channel_mode(chMode);
            g_bitpoolTop   = chosenBp;
            g_bitpoolFloor = (minBp > 18u) ? minBp : 18u; /* 18 = 14 frames/packet: half the airtime of 37, for range */
            if (g_bitpoolFloor > chosenBp) g_bitpoolFloor = chosenBp;
            g_lastDropTick = g_lastBitpoolChange = GetTickCount();

            btstack_sbc_encoder_init(
                &g_sbcEncoderState,
                SBC_MODE_STANDARD,
                (int)blocks,
                (int)subbands,
                sbcAlloc,
                (int)g_sampleRate,
                (int)g_bitpool,
                map_sbc_channel_mode(chMode)
            );
            g_numAudioFrames = (uint16_t)btstack_sbc_encoder_num_audio_frames();
            /* Prime Bluedroid SBC encoder with 1 silent frame so sbc_buffer_length() returns real frame size (~89-95 B)! */
            memset(g_sbcPcmIn, 0, sizeof(g_sbcPcmIn));
            btstack_sbc_encoder_process_data(g_sbcPcmIn);
            g_sbcFrameBytes = btstack_sbc_encoder_sbc_buffer_length();
            if (g_sbcFrameBytes == 0u) g_sbcFrameBytes = 92u;

            BtLog_Printf("AUDIO SBC: Configurado %uHz chMode=%u->%u blocks=%u subbands=%u bitpool=%u (frame=%u B, %u samples)",
                         (unsigned)g_sampleRate, (unsigned)chMode, (unsigned)map_sbc_channel_mode(chMode),
                         (unsigned)blocks, (unsigned)subbands,
                         (unsigned)g_bitpool, (unsigned)g_sbcFrameBytes, (unsigned)g_numAudioFrames);
            break;
        }

        case A2DP_SUBEVENT_STREAM_ESTABLISHED: {
            uint8_t status = a2dp_subevent_stream_established_get_status(packet);
            uint16_t cid   = a2dp_subevent_stream_established_get_a2dp_cid(packet);
            int maxPay;
            if (status != ERROR_CODE_SUCCESS) {
                BtLog_Printf("AUDIO A2DP: Stream fallo al abrir (status=0x%02X)", (unsigned)status);
                g_audioState = BT360_AUDIO_STATE_IDLE;
                g_a2dpCid    = 0;
                return;
            }
            g_a2dpCid = cid;
            maxPay = a2dp_max_media_payload_size(cid, g_localSeid);
            if (maxPay > 64 && maxPay < (int)BT_AUDIO_MAX_RTP_PAYLOAD) {
                g_maxMediaPayload = (uint16_t)maxPay;
            } else {
                g_maxMediaPayload = BT_AUDIO_MAX_RTP_PAYLOAD;
            }
            BtLog_Printf("AUDIO A2DP: Stream establecido (maxPayload=%u B), iniciando reproduccion...",
                         (unsigned)g_maxMediaPayload);
            a2dp_source_start_stream(cid, g_localSeid);
            break;
        }

        case A2DP_SUBEVENT_STREAM_STARTED: {
            g_audioState       = BT360_AUDIO_STATE_STREAMING;
            g_canSendPending   = FALSE;
            g_rtpTimestamp     = 0;
            g_pcmReadIdx       = g_pcmWriteIdx;
            g_pcmPrimed        = FALSE;
            g_lastPaceTick     = GetTickCount();
            g_lastMecCheckTick = g_lastPaceTick;
            g_lastMecCount     = g_mecCallbacks;
            g_frameAccum       = 0;
            g_resamplePos      = 0;
            g_tickRequest      = 0u; /* no stale volume tick when a stream (re)starts */
            mec_start_if_needed();
            g_linkTuneStep     = 1u; /* range tuning of this ACL, sent from the tick when HCI is free */
            BtLog_Printf("AUDIO A2DP: Streaming SBC ACTIVO (%uHz, bitpool=%u, frame=%u B)!",
                         (unsigned)g_sampleRate, (unsigned)g_bitpool, (unsigned)g_sbcFrameBytes);
            BtLang_Notify(BL_DEV_CONNECTED,
                          (g_remoteName[0] != '\0') ? g_remoteName : BtLang_Str(BL_AUDIO_DEFAULT_NAME));
            /* AVRCP connect deferred 2.5s: its handshake competes for ACL and backs up the PCM ring at stream start */
            g_avrcpConnectAt = GetTickCount() + 2500u;
            break;
        }

        case A2DP_SUBEVENT_STREAM_SUSPENDED:
        case A2DP_SUBEVENT_STREAM_STOPPED: {
            g_canSendPending = FALSE;
            if (g_audioState == BT360_AUDIO_STATE_STREAMING) {
                g_audioState = BT360_AUDIO_STATE_CONNECTED;
            }
            mec_stop_if_active();
            BtLog_Printf("AUDIO A2DP: Stream detenido/pausado.");
            break;
        }

        case A2DP_SUBEVENT_STREAM_RELEASED:
        case A2DP_SUBEVENT_SIGNALING_CONNECTION_RELEASED: {
            BOOL wasActive = (g_audioState == BT360_AUDIO_STATE_STREAMING ||
                              g_audioState == BT360_AUDIO_STATE_CONNECTED) ? TRUE : FALSE;
            hci_con_handle_t oldHandle = g_audioConHandle;
            g_canSendPending     = FALSE;
            g_audioState         = BT360_AUDIO_STATE_IDLE;
            g_a2dpCid            = 0;
            g_audioConHandle     = HCI_CON_HANDLE_INVALID;
            g_connectedSinceTick = 0;
            g_avrcpVolPush       = FALSE;
            g_avrcpReady         = FALSE;
            g_avrcpAbsVolActive  = FALSE;
            if (g_avrcpCid != 0u) {
                avrcp_disconnect(g_avrcpCid);
                g_avrcpCid       = 0;
                g_avrcpConnected = FALSE;
            }
            mec_stop_if_active();
            if (wasActive && !g_pendingSwitch) {
                const char* devName = (g_remoteName[0] != '\0') ? g_remoteName : BtLang_Str(BL_AUDIO_DEFAULT_NAME);
                BtLog_Printf("AUDIO A2DP: Dispositivo de audio desconectado ('%s').", devName);
                BtLog_FlushToDisk(); /* a console froze right after this line once (TV mute test): pin the trail */
                BtLang_Notify(BL_DEV_DISCONNECTED, devName);
                BtLog_Printf("AUDIO A2DP: Aviso de desconexion enviado.");
                BtLog_FlushToDisk();
            }
            g_remoteName[0] = '\0';
            if (g_pendingSwitch) {
                /* Close old Classic ACL immediately so switching devices doesn't hit CSR8510 status=0x09! */
                if (oldHandle != HCI_CON_HANDLE_INVALID) {
                    gap_disconnect(oldHandle);
                    g_switchOldHandle = oldHandle;
                }
                g_pendingEarliest = GetTickCount() + 250u;
            }
            break;
        }

        case A2DP_SUBEVENT_STREAMING_CAN_SEND_MEDIA_PACKET_NOW: {
            g_canSendPending = FALSE;
            send_a2dp_sbc_packet();
            /* Continuous pipelining: if another full packet is already buffered, immediately request next TX slot! */
            if (g_audioState == BT360_AUDIO_STATE_STREAMING && g_a2dpCid != 0u &&
                g_mecActive && g_captureEnabled && !g_testToneActive && g_pcmPrimed) {
                uint32_t avail  = g_pcmWriteIdx - g_pcmReadIdx;
                uint32_t spp    = (uint32_t)g_numAudioFrames * (uint32_t)calc_frames_per_packet();
                uint32_t needed = (g_sampleRate == 44100u) ? ((spp * 480u) / 441u + 4u) : spp;
                g_wakeNeededSamples = needed ? needed : 896u;
                if (needed > 0u && avail >= needed) {
                    /* Reserve 1 Classic ACL slot ONLY for Classic BR/EDR gamepads (BLE uses separate LE buffers!) */
                    if (!BtHost_HasConnectedClassicBtPad() ||
                        hci_number_free_acl_slots_for_connection_type(BD_ADDR_TYPE_ACL) > 1) {
                        g_canSendPending = TRUE;
                        a2dp_source_stream_endpoint_request_can_send_now(g_a2dpCid, g_localSeid);
                    }
                }
            }
            break;
        }

        default:
            break;
    }
}

/* --- AVRCP Packet Handlers (Headphone +/- Volume Buttons <-> Xbox Sync) --- */
static void avrcp_common_packet_handler(uint8_t packet_type, uint16_t channel, uint8_t* packet, uint16_t size) {
    uint8_t subevent;
    (void)channel;
    (void)size;

    if (packet_type != HCI_EVENT_PACKET) return;
    if (hci_event_packet_get_type(packet) != HCI_EVENT_AVRCP_META) return;

    subevent = hci_event_avrcp_meta_get_subevent_code(packet);
    switch (subevent) {
        case AVRCP_SUBEVENT_CONNECTION_ESTABLISHED: {
            uint8_t  status = avrcp_subevent_connection_established_get_status(packet);
            uint16_t cid    = avrcp_subevent_connection_established_get_avrcp_cid(packet);
            if (status != ERROR_CODE_SUCCESS) {
                BtLog_Printf("AUDIO AVRCP: Conexion fallo (status=0x%02X)", (unsigned)status);
                g_avrcpConnected    = FALSE;
                g_avrcpReady        = FALSE;
                g_avrcpAbsVolActive = FALSE;
                if (g_avrcpCid == cid) g_avrcpCid = 0;
                return;
            }
            g_avrcpCid           = cid;
            g_avrcpConnected     = TRUE;
            g_avrcpReady         = FALSE;
            g_avrcpAbsVolActive  = FALSE;
            g_avrcpReadyFallback = GetTickCount() + 600u;
            g_avrcpVolPush       = TRUE; /* Deferred until NOTIFICATION_STATE completes or 600ms fallback! */
            g_avrcpVolRetries    = 0;
            g_avrcpVolRetryAt    = 0;
            BtLog_Printf("AUDIO AVRCP: Conectado cid=0x%04X -> registrando Volume Sync (%lu%%, modo silencioso)!",
                         (unsigned)cid, (unsigned long)g_volume);
            avrcp_controller_enable_notification(cid, AVRCP_NOTIFICATION_EVENT_VOLUME_CHANGED);
            /* the headset follows the music state, so its button sends PLAY or PAUSE as it should */
            avrcp_target_support_event(cid, AVRCP_NOTIFICATION_EVENT_PLAYBACK_STATUS_CHANGED);
            break;
        }
        case AVRCP_SUBEVENT_CONNECTION_RELEASED: {
            uint16_t cid = avrcp_subevent_connection_released_get_avrcp_cid(packet);
            if (cid == g_avrcpCid || g_avrcpCid == 0u) {
                g_avrcpCid          = 0;
                g_avrcpConnected    = FALSE;
                g_avrcpReady        = FALSE;
                g_avrcpAbsVolActive = FALSE;
                g_avrcpVolPush      = FALSE;
            }
            BtLog_Printf("AUDIO AVRCP: Desconectado cid=0x%04X.", (unsigned)cid);
            break;
        }
        default:
            break;
    }
}

static void avrcp_controller_event_handler(uint8_t packet_type, uint16_t channel, uint8_t* packet, uint16_t size) {
    uint8_t subevent;
    (void)channel;
    (void)size;

    if (packet_type != HCI_EVENT_PACKET) return;
    if (hci_event_packet_get_type(packet) != HCI_EVENT_AVRCP_META) return;

    subevent = hci_event_avrcp_meta_get_subevent_code(packet);
    if (subevent == AVRCP_SUBEVENT_NOTIFICATION_STATE) {
        uint8_t evtId = avrcp_subevent_notification_state_get_event_id(packet);
        if (evtId == AVRCP_NOTIFICATION_EVENT_VOLUME_CHANGED) {
            g_avrcpReady      = TRUE;
            g_avrcpVolRetryAt = 0;
            BtWorker_Wake();
        }
    } else if (subevent == AVRCP_SUBEVENT_SET_ABSOLUTE_VOLUME_RESPONSE) {
        uint8_t ctype = avrcp_subevent_set_absolute_volume_response_get_command_type(packet);
        if (ctype == AVRCP_CTYPE_RESPONSE_ACCEPTED || ctype == AVRCP_CTYPE_RESPONSE_CHANGED_STABLE) {
            g_avrcpAbsVolActive = TRUE;
        }
    } else if (subevent == AVRCP_SUBEVENT_NOTIFICATION_VOLUME_CHANGED) {
        uint8_t ctype  = avrcp_subevent_notification_volume_changed_get_command_type(packet);
        uint8_t absVol = avrcp_subevent_notification_volume_changed_get_absolute_volume(packet);
        DWORD   newPct = avrcp_vol_to_pct(absVol);
        DWORD   now    = GetTickCount();
        g_avrcpReady = TRUE;
        /* Ignore initial INTERIM handshake report so our saved /Hdd1/bt360_vol.bin stays intact on connect */
        if (ctype == AVRCP_CTYPE_RESPONSE_INTERIM) return;
        g_avrcpAbsVolActive = TRUE;
        /* Suppress echo of our own push within 400 ms */
        if ((now - g_avrcpLastPushTick) < 400u && g_avrcpLastPushedAbs != 0xFFu) {
            int diff = (int)absVol - (int)g_avrcpLastPushedAbs;
            if (diff >= -1 && diff <= 1) return;
        }
        if (g_muted && newPct == 0u) return;
        if (newPct != g_volume || (g_muted && newPct > 0u)) {
            g_volume       = newPct;
            if (newPct > 0u) g_muted = FALSE;
            g_volDirty     = TRUE;
            g_volDirtyTick = now;
            BtLog_Printf("AUDIO AVRCP: Volumen desde audifonos -> %lu%% (abs=%u/127, silencioso)",
                         (unsigned long)newPct, (unsigned)absVol);
        }
    }
}

static void avrcp_target_event_handler(uint8_t packet_type, uint16_t channel, uint8_t* packet, uint16_t size) {
    uint8_t subevent;
    (void)channel;
    (void)size;

    if (packet_type != HCI_EVENT_PACKET) return;
    if (hci_event_packet_get_type(packet) != HCI_EVENT_AVRCP_META) return;

    subevent = hci_event_avrcp_meta_get_subevent_code(packet);
    if (subevent == AVRCP_SUBEVENT_NOTIFICATION_VOLUME_CHANGED) {
        uint8_t absVol = avrcp_subevent_notification_volume_changed_get_absolute_volume(packet);
        DWORD   newPct = avrcp_vol_to_pct(absVol);
        g_volume       = newPct;
        if (newPct > 0u) g_muted = FALSE;
        g_volDirty     = TRUE;
        g_volDirtyTick = GetTickCount();
        BtLog_Printf("AUDIO AVRCP TG: Volumen recibido -> %lu%% (abs=%u/127, silencioso)",
                     (unsigned long)newPct, (unsigned)absVol);
    } else if (subevent == AVRCP_SUBEVENT_OPERATION) {
        uint8_t opId    = avrcp_subevent_operation_get_operation_id(packet);
        uint8_t pressed = avrcp_subevent_operation_get_button_pressed(packet);
        if (!pressed) return;

        if (opId == AVRCP_OPERATION_ID_VOLUME_UP) {
            DWORD nv = (g_volume <= 95u) ? (g_volume + 5u) : 100u;
            g_muted        = FALSE;
            g_volume       = nv;
            g_volDirty     = TRUE;
            g_volDirtyTick = GetTickCount();
            g_avrcpVolPush = TRUE;
        } else if (opId == AVRCP_OPERATION_ID_VOLUME_DOWN) {
            DWORD nv = (g_volume >= 5u) ? (g_volume - 5u) : 0u;
            if (nv > 0u) g_muted = FALSE;
            g_volume       = nv;
            g_volDirty     = TRUE;
            g_volDirtyTick = GetTickCount();
            g_avrcpVolPush = TRUE;
        } else if (opId == AVRCP_OPERATION_ID_MUTE) {
            g_muted        = g_muted ? FALSE : TRUE;
            g_volDirty     = TRUE;
            g_volDirtyTick = GetTickCount();
            g_avrcpVolPush = TRUE;
        } else if (opId == AVRCP_OPERATION_ID_PLAY || opId == AVRCP_OPERATION_ID_PAUSE ||
                   opId == AVRCP_OPERATION_ID_STOP || opId == AVRCP_OPERATION_ID_FORWARD ||
                   opId == AVRCP_OPERATION_ID_BACKWARD) {
            DWORD st = BtMusic_GetState();
            BtLog_Printf("AUDIO AVRCP TG: boton 0x%02X (musica %lu)", (unsigned)opId, (unsigned long)st);
            if (opId == AVRCP_OPERATION_ID_PLAY) {
                BtMusic_Command(BT360_MUSIC_PAUSE); /* toggles: some headsets only ever send PLAY */
            } else if (st == BT360_MUSIC_STATE_STOPPED) {
                return; /* earbuds send PAUSE when taken out of the ear: that must not start the music */
            } else if (opId == AVRCP_OPERATION_ID_PAUSE) {
                if (st == BT360_MUSIC_STATE_PLAYING) BtMusic_Command(BT360_MUSIC_PAUSE);
            } else {
                BtMusic_Command((opId == AVRCP_OPERATION_ID_STOP) ? BT360_MUSIC_STOP :
                                (opId == AVRCP_OPERATION_ID_FORWARD) ? BT360_MUSIC_NEXT : BT360_MUSIC_PREV);
            }
        }
    } else if (subevent == AVRCP_SUBEVENT_PLAY_STATUS_QUERY) {
        avrcp_target_play_status(avrcp_subevent_play_status_query_get_avrcp_cid(packet), 0xFFFFFFFFu, 0xFFFFFFFFu,
                                 (avrcp_playback_status_t)BtMusic_GetState());
    }
}

/* Finds the slot where the render driver keeps the frame it is mixing, by decoding the kernel's own code
 * (layout read from a 17559 kernel dump, 2026-12-03). Every instruction is checked, so another kernel
 * layout just leaves the TV mute off instead of writing to a wrong address:
 *   ord 802: lis r11,G@h / mr / addi r11,r11,G@l / mr / addis r11,r11,1 / addi r3,r11,X / b Capture
 *   Capture+0x74: bl GetFrame   (Capture gets G in r3, like every caller)
 *   GetFrame: addis r3,r3,A / addi r3,r3,B / b Acquire   -> obj = G + (A<<16) + B
 *   Acquire: ... stw r3,0x30(r31)                        -> slot = obj + 0x30 */
static ULONG branch_target(ULONG at, ULONG insn) {
    LONG li = (LONG)(insn & 0x03FFFFFCu);
    if (li & 0x02000000) li |= (LONG)0xFC000000;
    return at + (ULONG)li;
}

static PVOID* find_mix_frame_slot(ULONG cap802) {
    const ULONG* w = (const ULONG*)(uintptr_t)cap802;
    ULONG g, capture, getFrame, acquire, obj, i;
    const ULONG* f;
    const ULONG* a;

    if ((w[0] & 0xFFFF0000u) != 0x3D600000u || (w[2] & 0xFFFF0000u) != 0x396B0000u ||
        (w[6] & 0xFC000003u) != 0x48000000u) return NULL;
    g       = ((w[0] & 0xFFFFu) << 16) + (ULONG)(LONG)(SHORT)(w[2] & 0xFFFFu);
    capture = branch_target(cap802 + 24u, w[6]);
    if ((*(const ULONG*)(uintptr_t)(capture + 0x74u) & 0xFC000003u) != 0x48000001u) return NULL;
    getFrame = branch_target(capture + 0x74u, *(const ULONG*)(uintptr_t)(capture + 0x74u));
    f = (const ULONG*)(uintptr_t)getFrame;
    if ((f[0] & 0xFFFF0000u) != 0x3C630000u || (f[1] & 0xFFFF0000u) != 0x38630000u ||
        (f[2] & 0xFC000003u) != 0x48000000u) return NULL;
    obj     = g + ((f[0] & 0xFFFFu) << 16) + (ULONG)(LONG)(SHORT)(f[1] & 0xFFFFu);
    acquire = branch_target(getFrame + 8u, f[2]);
    a = (const ULONG*)(uintptr_t)acquire;
    for (i = 0; i < 12u; i++) {
        if (a[i] == 0x907F0030u) return (PVOID*)(uintptr_t)(obj + 0x30u); /* stw r3,0x30(r31) */
    }
    return NULL;
}

/* --- Public API --- */
VOID BtAudio_Init(VOID) {
    HANDLE hKrnl = NULL;
    avdtp_stream_endpoint_t* localSep;

    if (g_audioInited) return;

    memset(g_remoteAddr, 0, sizeof(g_remoteAddr));
    memset(g_remoteName, 0, sizeof(g_remoteName));
    memset(g_pcmRing, 0, sizeof(g_pcmRing));
    memset(g_mecFrame, 0, sizeof(g_mecFrame));
    g_audioLock = 0;

    /* Load persisted volume & mute state from /Hdd1/bt360_vol.bin */
    audio_vol_load();

    /* Dynamically resolve verified Xbox 360 kernel MEC audio capture exports (ord 800, 801, 802) */
    if (NT_SUCCESS(XexGetModuleHandle("xboxkrnl.exe", &hKrnl)) && hKrnl != NULL) {
        XexGetProcedureAddress(hKrnl, 800u, (PVOID*)&g_fnMecRegister);
        XexGetProcedureAddress(hKrnl, 801u, (PVOID*)&g_fnMecUnregister);
        XexGetProcedureAddress(hKrnl, 802u, (PVOID*)&g_fnMecCapture);
        g_mixFrameSlot = (g_fnMecCapture != NULL) ? find_mix_frame_slot((ULONG)(uintptr_t)g_fnMecCapture) : NULL;
        g_tvMuteEnabled = !BtFile_Exists("\\Device\\Harddisk0\\Partition1\\bt360_notvmute.txt");
        if (!g_tvMuteEnabled) BtLog_Printf("AUDIO TV: silencio de TV apagado por Hdd1:\\bt360_notvmute.txt.");
        BtLog_Printf("AUDIO TV: frame de mezcla %s (slot=%p).", g_mixFrameSlot ? "encontrado, silencio de TV disponible" : "NO encontrado, silencio de TV desactivado", (PVOID)g_mixFrameSlot);
        BtLog_Printf("AUDIO MEC: xboxkrnl exports -> Reg(800)=%p Unreg(801)=%p Cap(802)=%p",
                     (PVOID)(uintptr_t)g_fnMecRegister,
                     (PVOID)(uintptr_t)g_fnMecUnregister,
                     (PVOID)(uintptr_t)g_fnMecCapture);
    }

    /* Initialize SDP Server + A2DP Source + AVRCP Controller/Target SDP records */
    sdp_init();
    memset(g_a2dpSdpRecord, 0, sizeof(g_a2dpSdpRecord));
    a2dp_source_create_sdp_record(g_a2dpSdpRecord, 0x10001u, 0x0001u, "Blue360 Audio", "Blue360");
    sdp_register_service(g_a2dpSdpRecord);

    memset(g_avrcpCtrlSdpRecord, 0, sizeof(g_avrcpCtrlSdpRecord));
    avrcp_controller_create_sdp_record(g_avrcpCtrlSdpRecord, 0x10002u, 0x0003u, "Blue360 AVRCP CT", "Blue360");
    sdp_register_service(g_avrcpCtrlSdpRecord);

    memset(g_avrcpTargetSdpRecord, 0, sizeof(g_avrcpTargetSdpRecord));
    avrcp_target_create_sdp_record(g_avrcpTargetSdpRecord, 0x10003u, 0x0001u, "Blue360 AVRCP TG", "Blue360");
    sdp_register_service(g_avrcpTargetSdpRecord);

    /* Initialize AVRCP Controller + Target (volume sync with Beats Solo Pro / Galaxy Buds Live) */
    avrcp_init();
    avrcp_register_packet_handler(&avrcp_common_packet_handler);
    avrcp_controller_init();
    avrcp_controller_register_packet_handler(&avrcp_controller_event_handler);
    avrcp_target_init();
    avrcp_target_register_packet_handler(&avrcp_target_event_handler);

    /* Initialize A2DP Source + 1 static SBC stream endpoint */
    a2dp_source_init();
    a2dp_source_register_packet_handler(&a2dp_source_packet_handler);

    localSep = a2dp_source_create_stream_endpoint(
        AVDTP_AUDIO,
        AVDTP_CODEC_SBC,
        g_sbcCapabilities,
        sizeof(g_sbcCapabilities),
        g_sbcConfigBuf,
        sizeof(g_sbcConfigBuf)
    );
    if (localSep != NULL) {
        avdtp_set_preferred_sampling_frequency(localSep, 48000u);
        g_localSeid = avdtp_stream_endpoint_seid(localSep);
        BtLog_Printf("AUDIO A2DP+AVRCP: Source inicializado (local_seid=%u, 48kHz pref, bitpool coex=%u / solo=%u).",
                     (unsigned)g_localSeid,
                     (unsigned)BT_AUDIO_MAX_BITPOOL_COEX,
                     (unsigned)BT_AUDIO_MAX_BITPOOL_SOLO);
    } else {
        BtLog_Printf("AUDIO A2DP ERR: No se pudo crear stream endpoint SBC!");
    }

    g_audioInited = TRUE;
}

VOID BtAudio_OnBtStackReady(VOID) {
    g_btStackReady = TRUE;
}

VOID BtAudio_TickPassive(VOID) {
    DWORD now = GetTickCount();
    DWORD elapsedMs;
    uint32_t samplesPerPacket;

    /* Execute queued audio device switch cleanly once previous connection is IDLE + SDP client is ready! */
    if (g_pendingSwitch) {
        BOOL readyNow;
        BOOL timedOut;
        /* Paging the new headset while the old ACL is still disconnecting wedges the CSR8510 clone (USB drop) */
        if (g_switchOldHandle != HCI_CON_HANDLE_INVALID && hci_connection_for_handle(g_switchOldHandle) == NULL) {
            g_switchOldHandle = HCI_CON_HANDLE_INVALID;
        }
        readyNow = (g_audioState == BT360_AUDIO_STATE_IDLE &&
                    g_switchOldHandle == HCI_CON_HANDLE_INVALID &&
                    (int32_t)(now - g_pendingEarliest) >= 0 &&
                    !BtHost_NameRequestBusy() &&
                    sdp_client_ready()) ? TRUE : FALSE;
        timedOut = ((int32_t)(now - g_pendingDeadline) >= 0 && sdp_client_ready()) ? TRUE : FALSE;
        if (readyNow || timedOut) {
            uint8_t nextAddr[6];
            char    nextName[BT360_IPC_NAME_LEN];
            g_pendingSwitch   = FALSE;
            g_switchOldHandle = HCI_CON_HANDLE_INVALID;
            if (timedOut && g_audioState != BT360_AUDIO_STATE_IDLE) {
                g_a2dpCid        = 0;
                g_audioState     = BT360_AUDIO_STATE_IDLE;
                g_audioConHandle = HCI_CON_HANDLE_INVALID;
            }
            memcpy(nextAddr, g_pendingAddr, 6u);
            memcpy(nextName, g_pendingName, sizeof(nextName));
            BtLog_Printf("AUDIO A2DP: %s -> conectando ahora a '%s'...",
                         readyNow ? "Cierre completado" : "Timeout cierre anterior", nextName);
            start_a2dp_connect_now(nextAddr, nextName);
        }
    }

    /* Watchdog for wedged CONNECTED-without-STREAMING state (e.g. incoming Buds Live L2CAP media hang):
     * after 3.0s without stream, cleanly bounce and queue an immediate outgoing A2DP reconnect! */
    if (g_audioState == BT360_AUDIO_STATE_CONNECTED && g_connectedSinceTick != 0u &&
        (now - g_connectedSinceTick) >= 3000u) {
        uint8_t retryAddr[6];
        char    retryName[BT360_IPC_NAME_LEN];
        memcpy(retryAddr, g_remoteAddr, 6u);
        memcpy(retryName, g_remoteName, sizeof(retryName));
        BtLog_Printf("AUDIO A2DP: Watchdog CONNECTED sin stream (3s) -> reiniciando conexion saliente limpia.");
        g_connectedSinceTick = 0u;
        if (!g_pendingSwitch && (retryAddr[0] | retryAddr[1] | retryAddr[2] | retryAddr[3] | retryAddr[4] | retryAddr[5]) != 0u) {
            memcpy(g_pendingAddr, retryAddr, 6u);
            memcpy(g_pendingName, retryName, sizeof(g_pendingName));
            g_pendingSwitch   = TRUE;
            g_pendingEarliest = now + 450u;
            g_pendingDeadline = now + 8000u;
        }
        if (g_avrcpCid != 0u) {
            avrcp_disconnect(g_avrcpCid);
            g_avrcpCid          = 0;
            g_avrcpConnected    = FALSE;
            g_avrcpReady        = FALSE;
            g_avrcpAbsVolActive = FALSE;
        }
        if (g_a2dpCid != 0u) {
            a2dp_source_disconnect(g_a2dpCid);
        } else if (g_audioConHandle != HCI_CON_HANDLE_INVALID) {
            gap_disconnect(g_audioConHandle);
        }
    }

    /* Deferred AVRCP connect (safe if headset already initiated it) */
    if (g_avrcpConnectAt != 0u && (int32_t)(now - g_avrcpConnectAt) >= 0) {
        g_avrcpConnectAt = 0u;
        if (g_audioState == BT360_AUDIO_STATE_STREAMING && !g_avrcpConnected && g_avrcpCid == 0u) {
            uint16_t avCid = 0;
            if (avrcp_connect(g_remoteAddr, &avCid) == ERROR_CODE_SUCCESS) {
                g_avrcpCid = avCid;
            }
        }
    }

    /* Debounced volume save to /Hdd1/bt360_vol.bin (600 ms after last change) */
    if (g_volDirty && (now - g_volDirtyTick) >= 600u) {
        g_volDirty = FALSE;
        audio_vol_save();
    }

    /* Advance AVRCP ready fallback if headset ignores GET_CAPABILITIES */
    if (g_avrcpConnected && !g_avrcpReady && (int32_t)(now - g_avrcpReadyFallback) >= 0) {
        g_avrcpReady = TRUE;
    }

    if (g_avrcpConnected && g_avrcpCid != 0u) { /* does nothing while the state is the same */
        avrcp_target_set_playback_status(g_avrcpCid, (avrcp_playback_status_t)BtMusic_GetState());
    }

    /* Push pending Absolute Volume update with 50 ms retry on COMMAND_DISALLOWED (Option B silent sync!) */
    if (g_avrcpVolPush && g_avrcpConnected && g_avrcpReady && g_avrcpCid != 0u &&
        (int32_t)(now - g_avrcpVolRetryAt) >= 0) {
        uint8_t absVol = pct_to_avrcp_vol(g_muted ? 0u : g_volume);
        uint8_t st     = avrcp_controller_set_absolute_volume(g_avrcpCid, absVol);
        if (st == ERROR_CODE_SUCCESS) {
            g_avrcpVolPush       = FALSE;
            g_avrcpVolRetries    = 0;
            g_avrcpLastPushedAbs = absVol;
            g_avrcpLastPushTick  = now;
            avrcp_target_volume_changed(g_avrcpCid, absVol);
        } else if (st == ERROR_CODE_COMMAND_DISALLOWED && g_avrcpVolRetries < 10u) {
            g_avrcpVolRetries++;
            g_avrcpVolRetryAt = now + 50u;
        } else {
            g_avrcpVolPush    = FALSE;
            g_avrcpVolRetries = 0;
        }
    }

    /* Handle clean MEC re-enable after title switch (e.g. exiting BT360 Manager -> Aurora/Game) */
    if (g_mecResumeAtTick != 0u && (int32_t)(now - g_mecResumeAtTick) >= 0) {
        g_mecResumeAtTick  = 0u;
        g_captureEnabled   = TRUE;
        g_lastMecCheckTick = now;
        g_lastMecCount     = g_mecCallbacks;
    }

    if (g_audioState != BT360_AUDIO_STATE_STREAMING || g_a2dpCid == 0u) {
        return;
    }

    /* Range tuning for the headphone link only (pads keep the global 2 s timeout): a 5 s supervision
     * timeout, so walking through a weak spot fades instead of disconnecting. (Forcing 2 Mbps EDR was
     * tried and is a no-op: the CSR dongle has no 3 Mbps, BTstack already sends 0xEE1C.) */
    if (g_linkTuneStep != 0u && g_audioConHandle != HCI_CON_HANDLE_INVALID && hci_can_send_command_packet_now()) {
        hci_send_cmd(&hci_write_link_supervision_timeout, g_audioConHandle, 0x1F40u); /* 8000 x 0.625 ms */
        g_linkTuneStep = 0u;
        BtLog_Printf("AUDIO A2DP: enlace ajustado para alcance (supervision 5 s).");
    }

    /* Detect XAudio title-switch reset: if MEC is active but 0 callbacks arrived in 800 ms,
     * the previous title's XAudio context was torn down -> re-register cleanly in new title! */
    if (g_mecActive && (now - g_lastMecCheckTick) >= 800u) {
        uint32_t curCnt = g_mecCallbacks;
        g_lastMecCheckTick = now;
        if (curCnt == g_lastMecCount) {
            BtLog_Printf("AUDIO MEC: Cambio de titulo detectado (0 callbacks en 800ms) -> re-registrando MEC en 1.8s...");
            g_mecActive       = FALSE;
            g_mecHandle       = NULL;
            g_mecResumeAtTick = now + 1800u;
        } else {
            g_lastMecCount = curCnt;
        }
    }

    /* Sync MEC capture toggle while streaming */
    if (g_captureEnabled && !g_mecActive && g_mecResumeAtTick == 0u) {
        mec_start_if_needed();
        g_pcmPrimed        = FALSE;
        g_pcmReadIdx       = g_pcmWriteIdx;
        g_lastMecCheckTick = now;
        g_lastMecCount     = g_mecCallbacks;
    } else if (!g_captureEnabled && g_mecActive) {
        mec_stop_if_active();
        g_pcmPrimed = FALSE;
    }

    /* Log one-time MEC sample snapshot from passive thread (never from MEC callback!) */
    if (g_mecDiagState == 1u) {
        g_mecDiagState = 2u;
        __lwsync();
        BtLog_Printf("AUDIO MEC DIAG: f[0..5]=(%d,%d,%d,%d,%d,%d) f[256..259]=(%d,%d,%d,%d) (x10000)",
                     (int)(g_mecDiagSnap[0] * 10000.0f), (int)(g_mecDiagSnap[1] * 10000.0f),
                     (int)(g_mecDiagSnap[2] * 10000.0f), (int)(g_mecDiagSnap[3] * 10000.0f),
                     (int)(g_mecDiagSnap[4] * 10000.0f), (int)(g_mecDiagSnap[5] * 10000.0f),
                     (int)(g_mecDiagSnap[8] * 10000.0f), (int)(g_mecDiagSnap[9] * 10000.0f),
                     (int)(g_mecDiagSnap[10] * 10000.0f), (int)(g_mecDiagSnap[11] * 10000.0f));
    }

    samplesPerPacket = (uint32_t)g_numAudioFrames * (uint32_t)calc_frames_per_packet();
    if (samplesPerPacket == 0u) samplesPerPacket = 512u;

    /* Master-clock pacing: when MEC is active (and not playing test tone), drive A2DP packets
     * directly from the 48 kHz hardware MEC ring buffer -> ZERO drift, ZERO underruns, ZERO clicks! */
    if (g_mecActive && g_captureEnabled && !g_testToneActive) {
        uint32_t wIdx  = g_pcmWriteIdx;
        uint32_t rIdx  = g_pcmReadIdx;
        uint32_t avail = wIdx - rIdx;
        uint32_t needed = (g_sampleRate == 44100u) ? ((samplesPerPacket * 480u) / 441u + 4u) : samplesPerPacket;

        /* Gentle latency trim only if ring ever backs up > 69 ms (trims to 32 ms instead of violent 40ms jumps) */
        g_wakeNeededSamples = needed ? needed : 896u;
        if (avail > BT_AUDIO_TRIM_THRESHOLD) {
            g_pcmReadIdx = wIdx - BT_AUDIO_TRIM_TARGET;
            avail = BT_AUDIO_TRIM_TARGET;
            g_audioDrops++;
            sbc_adapt_bitpool(TRUE, now);
        } else {
            sbc_adapt_bitpool(FALSE, now);
        }
        /* TV plays again only on a real stall (no packet for 1 s); a few drops keep the TV muted
         * (unmuting on every trim brought the doubled audio back on a weak link, console test 2026-12-03) */
        g_tvMuteHold = (now - g_lastPktTick > 1000u) ? TRUE : FALSE;

        /* Lightweight 5-second streaming telemetry (helps verify 0 drops, 0 underruns, exact rate) */
        g_statsLoopTicks++;
        if (g_lastStatsTick == 0u) {
            g_lastStatsTick  = now;
            g_statsPrevSent  = g_framesSent;
            g_statsPrevMec   = g_mecCallbacks;
            g_statsPrevDrops = g_audioDrops;
        } else if ((now - g_lastStatsTick) >= 5000u) {
            uint32_t dSent = g_framesSent - g_statsPrevSent;
            uint32_t dMec  = g_mecCallbacks - g_statsPrevMec;
            /* need = packets that carry 5 s of audio at the current frames/packet (268 at 7, 208 at 9) */
            BtLog_Printf("AUDIO STATS (5s): pkts=%u need=%u bp=%u mec=%u avail=%u drops=%u under=%u fpp=%u loops=%u tvmute=%u",
                         (unsigned)dSent,
                         (unsigned)(((uint32_t)g_sampleRate * 5u) /
                                    ((uint32_t)(g_numAudioFrames ? g_numAudioFrames : 128u) * calc_frames_per_packet())),
                         (unsigned)g_bitpool, (unsigned)dMec, (unsigned)avail,
                         (unsigned)g_audioDrops, (unsigned)g_audioUnderruns,
                         (unsigned)calc_frames_per_packet(), (unsigned)g_statsLoopTicks,
                         (unsigned)g_tvMuteFrames);
            g_tvMuteFrames = 0u;
            g_statsPrevDrops = g_audioDrops;
            g_lastStatsTick  = now;
            g_statsPrevSent  = g_framesSent;
            g_statsPrevMec   = g_mecCallbacks;
            g_statsLoopTicks = 0;
        }

        if (!g_pcmPrimed) {
            if (avail >= BT_AUDIO_PREBUFFER_FRAMES) {
                g_pcmPrimed = TRUE;
            } else {
                g_lastPaceTick = now;
                return;
            }
        }

        if (avail >= needed && !g_canSendPending) {
            /* Reserve 1 CSR8510 Classic ACL buffer ONLY for Classic BR/EDR gamepads (BLE uses separate LE buffers!) */
            if (BtHost_HasConnectedClassicBtPad() && hci_number_free_acl_slots_for_connection_type(BD_ADDR_TYPE_ACL) <= 1) {
                g_lastPaceTick = now;
                return;
            }
            g_canSendPending = TRUE;
            a2dp_source_stream_endpoint_request_can_send_now(g_a2dpCid, g_localSeid);
        }
        g_lastPaceTick = now;
        return;
    }

    /* Fallback timer pacing (for 440 Hz test tone or when MEC capture is paused) */
    elapsedMs = now - g_lastPaceTick;
    if (elapsedMs == 0u) return;
    if (elapsedMs > 50u) elapsedMs = 50u;
    g_lastPaceTick = now;

    g_frameAccum += (elapsedMs * (uint32_t)g_sampleRate) / 1000u;
    if (g_frameAccum >= samplesPerPacket && !g_canSendPending) {
        g_frameAccum -= samplesPerPacket;
        if (g_frameAccum > samplesPerPacket * 2u) {
            g_frameAccum = 0u;
        }
        g_canSendPending = TRUE;
        a2dp_source_stream_endpoint_request_can_send_now(g_a2dpCid, g_localSeid);
    }
}

static BOOL start_a2dp_connect_now(const uint8_t bdAddr[6], const char* optionalName) {
    uint8_t  status;
    uint16_t cid = 0;

    memcpy(g_remoteAddr, bdAddr, 6u);
    memset(g_remoteName, 0, sizeof(g_remoteName));
    if (optionalName != NULL && optionalName[0] != '\0') {
        size_t len = strlen(optionalName);
        if (len >= BT360_IPC_NAME_LEN) len = BT360_IPC_NAME_LEN - 1u;
        memcpy(g_remoteName, optionalName, len);
    } else {
        RtlSnprintf(g_remoteName, sizeof(g_remoteName) - 1u, "%02X:%02X:%02X:%02X:%02X:%02X",
                    bdAddr[0], bdAddr[1], bdAddr[2], bdAddr[3], bdAddr[4], bdAddr[5]);
    }

    g_audioState = BT360_AUDIO_STATE_CONNECTING;
    status = a2dp_source_establish_stream(g_remoteAddr, &cid);
    BtLog_Printf("AUDIO A2DP: Conectando a %s (%02X:%02X:%02X:%02X:%02X:%02X) -> st=0x%02X cid=0x%04X",
                 g_remoteName,
                 bdAddr[0], bdAddr[1], bdAddr[2], bdAddr[3], bdAddr[4], bdAddr[5],
                 (unsigned)status, (unsigned)cid);
    if (status != ERROR_CODE_SUCCESS) {
        g_audioState = BT360_AUDIO_STATE_IDLE;
        return FALSE;
    }
    g_a2dpCid = cid;
    return TRUE;
}

BOOL BtAudio_Connect(const uint8_t bdAddr[6], const char* optionalName) {
    if (!g_audioInited || !g_btStackReady || bdAddr == NULL) {
        return FALSE;
    }

    /* Short-circuit if we are ALREADY streaming, connected, or connecting to this exact device! */
    if (g_audioState != BT360_AUDIO_STATE_IDLE && memcmp(g_remoteAddr, bdAddr, 6u) == 0) {
        return TRUE;
    }

    /* If another audio device is active/connecting OR sdp_client is still busy, queue a clean switch! */
    if ((g_audioState != BT360_AUDIO_STATE_IDLE && g_a2dpCid != 0u) || !sdp_client_ready()) {
        memcpy(g_pendingAddr, bdAddr, 6u);
        memset(g_pendingName, 0, sizeof(g_pendingName));
        if (optionalName != NULL && optionalName[0] != '\0') {
            size_t len = strlen(optionalName);
            if (len >= BT360_IPC_NAME_LEN) len = BT360_IPC_NAME_LEN - 1u;
            memcpy(g_pendingName, optionalName, len);
        }
        g_pendingSwitch   = TRUE;
        g_pendingEarliest = GetTickCount() + 250u;
        g_pendingDeadline = GetTickCount() + 2500u;
        BtLog_Printf("AUDIO A2DP: Cambiando de '%s' a '%s' (esperando cierre/SDP limpio)...",
                     g_remoteName[0] ? g_remoteName : "Audio",
                     g_pendingName[0] ? g_pendingName : "Nuevo Audio");
        if (g_avrcpCid != 0u) {
            avrcp_disconnect(g_avrcpCid);
            g_avrcpCid          = 0;
            g_avrcpConnected    = FALSE;
            g_avrcpReady        = FALSE;
            g_avrcpAbsVolActive = FALSE;
        }
        mec_stop_if_active();
        if (g_a2dpCid != 0u && g_audioState != BT360_AUDIO_STATE_CONNECTING) {
            a2dp_source_disconnect(g_a2dpCid);
        }
        return TRUE;
    }

    g_pendingSwitch = FALSE;
    if (BtHost_NameRequestBusy()) {
        /* never page while a remote name request runs (see BtHost_NameRequestBusy): the pending path waits for it */
        memcpy(g_pendingAddr, bdAddr, 6u);
        memset(g_pendingName, 0, sizeof(g_pendingName));
        if (optionalName != NULL && optionalName[0] != '\0') {
            size_t len = strlen(optionalName);
            if (len >= BT360_IPC_NAME_LEN) len = BT360_IPC_NAME_LEN - 1u;
            memcpy(g_pendingName, optionalName, len);
        }
        g_pendingSwitch   = TRUE;
        g_pendingEarliest = GetTickCount() + 50u;
        g_pendingDeadline = GetTickCount() + 6000u;
        BtLog_Printf("AUDIO A2DP: Peticion de nombre en curso -> conexion a '%s' en espera.",
                     g_pendingName[0] ? g_pendingName : "Audio");
        return TRUE;
    }
    return start_a2dp_connect_now(bdAddr, optionalName);
}

VOID BtAudio_CancelPendingForAddr(const uint8_t bdAddr[6]) {
    if (bdAddr != NULL && g_pendingSwitch && memcmp(g_pendingAddr, bdAddr, 6u) == 0) {
        g_pendingSwitch = FALSE;
    }
}

BOOL BtAudio_Disconnect(VOID) {
    hci_con_handle_t oldHandle = g_audioConHandle;
    g_pendingSwitch = FALSE;
    if (g_avrcpCid != 0u) {
        avrcp_disconnect(g_avrcpCid);
        g_avrcpCid          = 0;
        g_avrcpConnected    = FALSE;
        g_avrcpReady        = FALSE;
        g_avrcpAbsVolActive = FALSE;
    }
    g_avrcpVolPush = FALSE;
    if (g_a2dpCid != 0u) {
        a2dp_source_disconnect(g_a2dpCid);
        g_a2dpCid = 0;
    }
    if (oldHandle != HCI_CON_HANDLE_INVALID) {
        gap_disconnect(oldHandle);
        g_audioConHandle = HCI_CON_HANDLE_INVALID;
    }
    g_audioState         = BT360_AUDIO_STATE_IDLE;
    g_connectedSinceTick = 0;
    g_canSendPending     = FALSE;
    g_testToneActive     = FALSE;
    g_remoteName[0]      = '\0';
    mec_stop_if_active();
    return TRUE;
}

DWORD BtAudio_GetVolume(VOID) {
    return g_volume;
}

BOOL BtAudio_SetVolume(DWORD volume0to100) {
    if (volume0to100 > 100u) volume0to100 = 100u;
    g_volume       = volume0to100;
    g_tickRequest  = volume0to100 + 1u; /* audible feedback in the headphones at the new level */
    g_volDirty     = TRUE;
    g_volDirtyTick = GetTickCount();
    g_avrcpVolPush = TRUE;
    return TRUE;
}

BOOL BtAudio_SetMute(BOOL mute) {
    g_muted        = mute ? TRUE : FALSE;
    g_volDirty     = TRUE;
    g_volDirtyTick = GetTickCount();
    g_avrcpVolPush = TRUE;
    return TRUE;
}

BOOL BtAudio_SetCaptureEnabled(BOOL enable) {
    /* Special value 2 = clean temporary unregister right before XLaunchNewImage title switch! */
    if ((int)enable == 2) {
        if (g_captureEnabled) {
            mec_stop_if_active();
            g_mecResumeAtTick = GetTickCount() + 2200u;
            BtLog_Printf("AUDIO MEC: Pausa limpia por cambio de titulo (se reanudara en 2.2s).");
        }
        return TRUE;
    }
    g_mecResumeAtTick = 0u;
    g_captureEnabled  = enable ? TRUE : FALSE;
    return TRUE;
}

BOOL BtAudio_PlayTestTone(VOID) {
    g_jingleStart    = TRUE;
    g_testToneActive = TRUE;
    BtLog_Printf("AUDIO TONE: Melodia de prueba (izq/der + acorde) activada.");
    return TRUE;
}

VOID BtAudio_GetStatus(BT360_IPC_AUDIO_STATUS* outStatus) {
    KIRQL oldIrql;
    if (outStatus == NULL) return;
    memset(outStatus, 0, sizeof(*outStatus));

    oldIrql = KfAcquireSpinLock(&g_audioLock);
    outStatus->state          = g_audioState;
    outStatus->volume         = (uint8_t)g_volume;
    outStatus->muted          = g_muted ? 1u : 0u;
    outStatus->captureEnabled = g_captureEnabled ? 1u : 0u;
    outStatus->captureActive  = g_mecActive ? 1u : 0u;
    outStatus->testToneActive = g_testToneActive ? 1u : 0u;
    outStatus->bitpool        = g_bitpool;
    {
        uint8_t flags = 0;
        if (g_avrcpConnected)          flags |= BT360_AFLAG_AVRCP_CONN;
        if (g_avrcpAbsVolActive)       flags |= BT360_AFLAG_AVRCP_ABSVOL;
        if (BtHost_HasConnectedBtPad()) flags |= BT360_AFLAG_COEX_MODE;
        if (g_pendingSwitch)           flags |= BT360_AFLAG_SWITCHING;
        outStatus->audioFlags = flags;
    }
    memcpy(outStatus->bdAddr, g_remoteAddr, 6u);
    outStatus->sampleRate     = g_sampleRate;
    outStatus->framesSent     = g_framesSent;
    outStatus->mecCallbacks   = g_mecCallbacks;
    memcpy(outStatus->deviceName, g_remoteName, BT360_IPC_NAME_LEN);
    KfReleaseSpinLock(&g_audioLock, oldIrql);
}

uint8_t BtAudio_GetState(VOID) {
    return g_audioState;
}

uint16_t BtAudio_GetSampleRate(VOID) {
    return g_sampleRate;
}
