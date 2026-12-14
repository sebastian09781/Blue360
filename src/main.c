#include "krnl_usbd.h"
#include "bt360_log.h"
#include "bt360_remap.h"
#include "bt360_xinput.h"
#include "bt360_audio.h"
#include "bt360_host.h"
#include "bt360_music.h"
#include "bt360_guide.h"
#include "hci_transport_xb360.h"
#include "btstack_port_xb360.h"

#include "../manager/updater.h"   /* BLUE360_VERSION: one number for the plugin and the Manager */
#include <string.h>

/* Ordinal 29 (v3.4.1; older plugins lack it): lets the Manager spot an old plugin DashLaunch still loads. */
BOOL Bt360Ipc_GetVersion(char* out, DWORD cap) {
    if (out == NULL || cap == 0u) return FALSE;
    strncpy(out, BLUE360_VERSION, cap - 1u);
    out[cap - 1u] = '\0';
    return TRUE;
}

static volatile BOOL g_workerRunning    = FALSE;
static volatile BOOL g_workerEventReady = FALSE;
__declspec(align(16)) static BYTE g_workerWakeEvent[32];

VOID BtWorker_Wake(VOID) {
    if (g_workerEventReady) {
        KeSetEvent(g_workerWakeEvent, 0, FALSE);
    }
}

static VOID BtWorkerThread(PVOID Param) {
    LARGE_INTEGER_K waitFallback;
    DWORD           lastLogFlushTick = 0;
    BOOL            wasStreaming     = FALSE;
    BOOL            guardsArmed      = FALSE;
    DWORD           startTick        = GetTickCount();
    BOOL            h1Trace;
    (void)Param;

    /* Auto-reset SynchronizationEvent (Type = 1) -> sub-0.2 ms event-driven wakeup from USB/MEC/IPC! */
    memset(g_workerWakeEvent, 0, sizeof(g_workerWakeEvent));
    KeInitializeEvent(g_workerWakeEvent, 1u, FALSE);
    g_workerEventReady = TRUE;

    /* 10 ms fallback timeout when idle; instant (<0.2 ms) wakeup via BtWorker_Wake() on any packet/audio frame */
    waitFallback.QuadPart = -100000LL;

    BtLog_Init();
    /* Dev switch: create Hdd1:\bt360_live.flag to mirror the log live over XBDM (tools/xbdm_listen.py) */
    BtLog_SetLiveMirror(BtFile_Exists("\\Device\\Harddisk0\\Partition1\\bt360_live.flag"));
    BtLog_Printf("============================================================");
    BtLog_Printf("LIVE MIRROR (XBDM): %s", BtFile_Exists("\\Device\\Harddisk0\\Partition1\\bt360_live.flag") ? "activo" : "apagado");
    /* Dev switch for freeze hunting (H1): write the log to disk on every worker pass, not every 1.5 s,
     * so a freeze keeps the lines up to the last few ms */
    h1Trace = BtFile_Exists("\\Device\\Harddisk0\\Partition1\\bt360_h1trace.txt");
    if (h1Trace) BtLog_Printf("H1 TRACE: log a disco en cada pasada (Hdd1:\\bt360_h1trace.txt)");
    BtLog_Printf("BT360 System Plugin v%s iniciado", BLUE360_VERSION);
    if (XboxKrnlVersion != NULL) {
        BtLog_Printf("Kernel Xbox 360: %u.%u.%u.%u",
                     (unsigned)XboxKrnlVersion->Major,
                     (unsigned)XboxKrnlVersion->Minor,
                     (unsigned)XboxKrnlVersion->Build,
                     (unsigned)XboxKrnlVersion->Qfe);
    }
    BtLog_Printf("Arquitectura: BTstack event-driven (Classic HID + BLE HOGP + BAS + A2DP/AVRCP) | Cero CRT en DISPATCH_LEVEL.");

    /* Apply UsbdSecPatch & register USB driver immediately (before bootWait) without resetting USB/Wi-Fi */
    BtRemap_Init();
    BtUsb_RegisterDriver();

    /* Wait briefly for XAM to finish boot initialization before installing XInput/XAM hooks */
    {
        LARGE_INTEGER_K bootWait;
        bootWait.QuadPart = -15000000LL; /* 1.5 s */
        KeDelayExecutionThread(0, FALSE, &bootWait);
    }

    BtXInput_Init();
    BtHost_Init();
    BtMusic_Init();
    BtGuide_Init(); /* early: the Guide builds its tabs once, near boot */
    BtLog_FlushToDisk();

    while (g_workerRunning) {
        DWORD now = GetTickCount();
        BOOL  streaming;

        BtUsb_PollPassive();
        BtPort_RunLoopTick();
        BtHost_TickPassive();
        BtMusic_TickPassive(); /* after BtHost_TickPassive: it reads the long RS press the audio hotkey saw */
        BtGuide_TickPassive();
        BtUsb_LogStuckTransfers();
        if (!guardsArmed && (now - startTick) >= 60000u) {
            guardsArmed = TRUE;
            BtXInput_InstallGuards();
        }

        /*
         * NEVER flush bt360.log to SATA HDD while actively streaming A2DP audio (avoids 300ms stalls!).
         * Flush cleanly when idle/connecting (every 1500 ms) and immediately when streaming stops.
         */
        streaming = (BtAudio_GetState() == BT360_AUDIO_STATE_STREAMING) ? TRUE : FALSE;
        if (h1Trace) {
            static DWORD lastBeat = 0;
            if (now - lastBeat >= 250u) {
                lastBeat = now;
                BtUsb_LogTraceState(BtXInput_VirtualReadCount());
            }
            BtLog_FlushToDisk(); /* returns at once when nothing new was logged */
        } else if (!streaming) {
            if (wasStreaming || (now - lastLogFlushTick) >= 1500u) {
                lastLogFlushTick = now;
                BtLog_FlushToDisk();
            }
        }
        wasStreaming = streaming;

        KeWaitForSingleObject(g_workerWakeEvent, 0u, 0u, FALSE, &waitFallback);
    }
}

BOOL APIENTRY DllMain(HANDLE hModule, DWORD dwReason, LPVOID lpReserved) {
    HANDLE   hThread = NULL;
    ULONG    tid     = 0;
    NTSTATUS st;

    (void)hModule;
    (void)lpReserved;

    if (dwReason == DLL_PROCESS_ATTACH) {
        g_workerRunning = TRUE;

        /*
         * Persistent system thread (survives title switches) pinned to Core 2 (HW Thread 4),
         * keeping Core 0 completely free for games and emulators. 48 KB stack for BTstack.
         */
        st = ExCreateThread(
            &hThread,
            0xC000u, /* 48 KB stack */
            &tid,
            XapiThreadStartup,
            BtWorkerThread,
            NULL,
            EX_CREATE_FLAG_SUSPENDED | EX_CREATE_FLAG_SYSTEM
        );

        if (NT_SUCCESS(st) && hThread != NULL) {
            XSetThreadProcessor(hThread, 4);
            SetThreadPriority(hThread, THREAD_PRIORITY_HIGHEST);
            ResumeThread(hThread);
            NtClose(hThread);
        } else {
            g_workerRunning = FALSE;
            return FALSE;
        }
    }

    return TRUE;
}
