#include "bt360_log.h"
#include "bt360_lang.h"
#include "krnl_usbd.h"
#include <stdarg.h>
#include <string.h>

#define BT_LOG_RING_SIZE  16384u
#define BT_LOG_LINE_MAX   256u
#define BT_LOG_CHUNK_MAX  4096u

static const char* const BT_LOG_PATH = "\\Device\\Harddisk0\\Partition1\\bt360.log";

static char           g_ring[BT_LOG_RING_SIZE];
static volatile ULONG g_ringHead = 0; /* next write position */
static volatile ULONG g_ringTail = 0; /* next read position  */
static ULONG          g_ringSpinLock = 0;
static volatile ULONG g_droppedBytes = 0;

/* Static scratch buffers protected by g_ringSpinLock (keeps DPC stack usage tiny!) */
static char           g_fmtBody[BT_LOG_LINE_MAX];
static char           g_fmtLine[BT_LOG_LINE_MAX + 32u];

static volatile BOOL g_loggerReady;
__declspec(align(16)) static BYTE g_logWakeEvent[32];
static VOID flush_disk_sync(VOID);

static VOID log_writer_thread(PVOID context) {
    LARGE_INTEGER_K timeout;
    (void)context;
    timeout.QuadPart = -10000000LL; /* Retry startup HDD availability every second. */
    for (;;) {
        DWORD started;
        KeWaitForSingleObject(g_logWakeEvent, 0u, 0u, FALSE, &timeout);
        flush_disk_sync();
        started = GetTickCount();
        BtLang_PollSettings();
        BtLog_SlowStage("config HDD (thread de IO)", started);
    }
}

VOID BtLog_Init(VOID) {
    g_ringHead     = 0;
    g_ringTail     = 0;
    g_ringSpinLock = 0;
    g_droppedBytes = 0;
    {
        HANDLE thread = NULL;
        ULONG tid = 0;
        KeInitializeEvent(g_logWakeEvent, 1u, FALSE);
        if (NT_SUCCESS(ExCreateThread(&thread, 0x8000u, &tid, XapiThreadStartup,
                                      log_writer_thread, NULL, EX_CREATE_FLAG_SYSTEM | 0x10000000u)) && thread) {
            g_loggerReady = TRUE;
            NtClose(thread);
        }
    }
}

/*
 * 100% kernel-safe at BOTH PASSIVE_LEVEL and DISPATCH_LEVEL (CPU 2 USBD callbacks):
 * - Uses xboxkrnl RtlVsnprintf / RtlSnprintf (ZERO libcmt CRT/TLS/HeapAlloc/CriticalSection!)
 * - Uses xboxkrnl KfAcquireSpinLock / KfReleaseSpinLock (proper IRQL raise + lwsync)
 * - Uses minimal stack space (static scratch buffers protected by spinlock)
 */
VOID BtLog_Printf(const char* fmt, ...) {
    va_list args;
    int     bodyLen;
    int     totalLen;
    DWORD   ticks;
    ULONG   used;
    ULONG   freeSpace;
    ULONG   i;
    KIRQL   oldIrql;

    if (!fmt) {
        return;
    }

    ticks = GetTickCount();

    oldIrql = KfAcquireSpinLock(&g_ringSpinLock);

    va_start(args, fmt);
    bodyLen = RtlVsnprintf(g_fmtBody, sizeof(g_fmtBody) - 1u, fmt, args);
    va_end(args);

    if (bodyLen < 0 || bodyLen >= (int)(sizeof(g_fmtBody) - 1u)) {
        g_fmtBody[sizeof(g_fmtBody) - 1u] = '\0';
    } else {
        g_fmtBody[bodyLen] = '\0';
    }

    totalLen = RtlSnprintf(g_fmtLine, sizeof(g_fmtLine) - 1u, "[%08lu ms] %s\r\n",
                           (unsigned long)ticks, g_fmtBody);
    if (totalLen < 0 || totalLen >= (int)(sizeof(g_fmtLine) - 1u)) {
        totalLen = (int)strlen(g_fmtLine);
    }

    used = (g_ringHead - g_ringTail) % BT_LOG_RING_SIZE;
    freeSpace = (BT_LOG_RING_SIZE - 1u) - used;
    /* No disk flush while streaming, so BTstack's chatty BT[INF] lines would fill the ring and
     * starve our own lines (AUDIO STATS etc.): keep the second half for non-BT[INF] lines. */
    if (used > BT_LOG_RING_SIZE / 2u && strncmp(g_fmtBody, "BT[INF]", 7) == 0) {
        g_droppedBytes += (ULONG)totalLen;
    } else if ((ULONG)totalLen <= freeSpace) {
        for (i = 0; i < (ULONG)totalLen; i++) {
            g_ring[g_ringHead] = g_fmtLine[i];
            g_ringHead = (g_ringHead + 1u) % BT_LOG_RING_SIZE;
        }
    } else {
        g_droppedBytes += (ULONG)totalLen;
    }

    KfReleaseSpinLock(&g_ringSpinLock, oldIrql);
}

VOID BtLog_SlowStage(const char* stage, DWORD started) {
    DWORD elapsed = GetTickCount() - started;
    if (elapsed >= 50u) BtLog_Printf("SLOW STAGE: %s demorou %lu ms", stage, (unsigned long)elapsed);
}

/* Static flush buffer (strictly used by the dedicated logger thread). */
static char           g_flushChunk[BT_LOG_CHUNK_MAX];

BOOL BtFile_Exists(const char* ntPath) {
    ANSI_STRING       pathStr;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK   iosb;
    HANDLE            h = NULL;
    RtlInitAnsiString(&pathStr, ntPath);
    oa.RootDirectory = NULL;
    oa.ObjectName    = &pathStr;
    oa.Attributes    = OBJ_CASE_INSENSITIVE;
    memset(&iosb, 0, sizeof(iosb));
    if (!NT_SUCCESS(NtCreateFile(&h, GENERIC_READ | SYNCHRONIZE, &oa, &iosb, NULL, FILE_ATTRIBUTE_NORMAL,
                                 FILE_SHARE_READ, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE)) ||
        h == NULL) return FALSE;
    NtClose(h);
    return TRUE;
}

/* MUST be called strictly at PASSIVE_LEVEL (worker thread). */
/* Public callers only signal; the logger is the sole owner of file IO/scratch. */
VOID BtLog_FlushToDisk(VOID) {
    if (g_loggerReady) KeSetEvent(g_logWakeEvent, 0, FALSE);
}

static VOID flush_disk_sync(VOID) {
    ULONG             count;
    ANSI_STRING       pathStr;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK   iosb;
    HANDLE            hFile = NULL;
    NTSTATUS          st;
    LARGE_INTEGER_K   writeOff;
    KIRQL             oldIrql;

    /* Fast empty check */
    if (g_ringTail == g_ringHead) {
        return;
    }

    RtlInitAnsiString(&pathStr, BT_LOG_PATH);
    oa.RootDirectory = NULL;
    oa.ObjectName    = &pathStr;
    oa.Attributes    = OBJ_CASE_INSENSITIVE;
    memset(&iosb, 0, sizeof(iosb));

    /* Single open per flush call, without FILE_WRITE_THROUGH (avoids 300ms SATA flush stalls!) */
    st = NtCreateFile(
        &hFile,
        FILE_APPEND_DATA | SYNCHRONIZE,
        &oa,
        &iosb,
        NULL,
        FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        FILE_OPEN_IF,
        FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE
    );

    if (!NT_SUCCESS(st) || hFile == NULL) {
        return;
    }

    for (;;) {
        count = 0;
        oldIrql = KfAcquireSpinLock(&g_ringSpinLock);
        while (g_ringTail != g_ringHead && count < BT_LOG_CHUNK_MAX) {
            g_flushChunk[count++] = g_ring[g_ringTail];
            g_ringTail = (g_ringTail + 1u) % BT_LOG_RING_SIZE;
        }
        KfReleaseSpinLock(&g_ringSpinLock, oldIrql);

        if (count == 0) {
            break;
        }

        writeOff.u.LowPart  = 0xFFFFFFFFu; /* FILE_WRITE_TO_END_OF_FILE */
        writeOff.u.HighPart = -1;
        memset(&iosb, 0, sizeof(iosb));
        NtWriteFile(hFile, NULL, NULL, NULL, &iosb, g_flushChunk, count, &writeOff);
    }

    NtClose(hFile);
}
