#ifndef BT360_WORKER_POLICY_H
#define BT360_WORKER_POLICY_H

#include "krnl_usbd.h"

/* The upstream XDK worker uses HW thread 4 and THREAD_PRIORITY_HIGHEST.
 * xSDK's persistent default worker starts on HW thread 2 at the system default.
 * Reference: Jacckii/Xbox360-Series-Controllers-Native, docs/INTERNALS.md
 * and xbox360/xa_plugin.c: system thread starvation below XAM priority 6.
 * KTHREAD offsets below are read-only and verified for retail kernel 17559.
 * Affinity/priority changes use kernel APIs; no KTHREAD field is patched. */
typedef struct {
    NTSTATUS affinityStatus;
    ULONG previousAffinity;
    LONG previousIncrement;
    LONG requestedIncrement;
    BYTE priorityBefore;
    BYTE priorityAfter;
    BYTE processBase;
    BYTE systemMax;
} BT_WORKER_POLICY;

static VOID bt_worker_apply_policy(PVOID thread, WORD kernelBuild, BT_WORKER_POLICY* result) {
    volatile BYTE* fields = (volatile BYTE*)thread;
    LONG increment = 2; /* Match upstream THREAD_PRIORITY_HIGHEST on other kernels. */
    result->priorityBefore = 0xFFu;
    result->priorityAfter = 0xFFu;
    result->processBase = 0xFFu;
    result->systemMax = 0xFFu;
    result->previousAffinity = 0;
    result->previousIncrement = 0;
    result->requestedIncrement = increment;
    result->affinityStatus = (NTSTATUS)0xC000000DL;
    if (thread == NULL) return;

    if (kernelBuild == 17559u) {
        BYTE base = fields[0xC9u];
        BYTE limit = fields[0xCAu];
        result->priorityBefore = fields[0x70u];
        result->processBase = base;
        result->systemMax = limit;
        if (base >= 2u && base <= 9u && limit >= base && limit <= 31u) {
            LONG target = (limit < 9u) ? limit : 9;
            increment = target - base;
        }
    }
    result->requestedIncrement = increment;
    result->previousIncrement = KeSetBasePriorityThread(thread, increment);
    result->affinityStatus = KeSetAffinityThread(thread, 1u << 4, &result->previousAffinity);
    if (kernelBuild == 17559u) result->priorityAfter = fields[0x70u];
}

static VOID bt_worker_configure_current(BT_WORKER_POLICY* result) {
    ULONG pcr;
    PVOID thread;
    __asm__ __volatile__("mr %0, 13" : "=r"(pcr));
    thread = (PVOID)(uintptr_t)*(volatile ULONG*)(uintptr_t)(pcr + 0x100u);
    bt_worker_apply_policy(thread, XboxKrnlVersion ? XboxKrnlVersion->Build : 0u, result);
}
#endif
