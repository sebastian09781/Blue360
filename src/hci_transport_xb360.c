#include "hci_transport_xb360.h"
#include "bt360_rtk_fw.h"
#include "bt360_usb_hid.h"
#include "bt360_xinput.h"
#include "bt360_detour.h"
#include "bt360_log.h"
#include "krnl_usbd.h"
#include "hci.h"
#include <ppcintrinsics.h>
#include <string.h>

/*
 * BT360 USB HCI Transport for Xbox 360 (100% static, ZERO CRT in DISPATCH_LEVEL!)
 *
 * - Dynamically opens EP0, Interrupt IN (HCI Events), Bulk IN (ACL RX), Bulk OUT (ACL TX)
 * - Cleanly closes all 4 endpoints in RemoveDevice with zero leaks
 * - PASSIVE_LEVEL -> CPU 2 DISPATCH_LEVEL uses static spinlock-protected TX ring +
 *   non-blocking static KDPC (TargetNumber = 3 => CPU 2, NO KeCallAndWaitForDpcRoutine!)
 * - CPU 2 DISPATCH_LEVEL -> PASSIVE_LEVEL uses static spinlock-protected RX ring
 * - Also supports DualShock 3 (VID=0x054C, PID=0x0268) USB pairing by writing our
 *   dongle's BD_ADDR to HID Feature Report 0xF5 when plugged into USB!
 */

#define BT_CSR_VID                  0x0A12u
#define BT_CSR_PID                  0x0001u
#define BT_SONY_VID                 0x054Cu
#define BT_DS3_PID                  0x0268u

#define USB_REQ_SET_CONFIGURATION   0x09u

#define BT_TX_QUEUE_CAP             16u
#define BT_RX_QUEUE_CAP             64u
#define BT_MAX_PKT_BYTES            688u /* 4 B HCI ACL header + 679 B 2-DH5 ACL payload + margin */

typedef struct _BT_PKT_SLOT {
    uint8_t  type;
    uint16_t len;
    uint8_t  data[BT_MAX_PKT_BYTES];
} BT_PKT_SLOT;

typedef struct _BT_USB_CTX {
    volatile BOOL  attached;
    volatile BOOL  ready;
    volatile BOOL  removing;
    volatile ULONG attachGen;
    PVOID          device;

    USHORT         vid;
    USHORT         pid;
    USHORT         bcdDevice;
    ULONG          speed;

    /* Control EP0 (HCI Commands) */
    BOOL           ctrlEpOpen;
    volatile BOOL  ctrlBusy;
    USB_CONTROL_TRB ctrlTrb;
    USB_TRB        ctrlCloseTrb;

    /* Interrupt IN (HCI Events) */
    BOOL           intEpFound;
    BOOL           intEpOpen;
    volatile BOOL  intPending;
    BYTE           intEpAddr;
    USHORT         intMaxPkt;
    BYTE           intInterval;
    ULONG          intErrCount;
    USB_TRB        intTrb;
    USB_TRB        intCloseTrb;

    /* Bulk IN (HCI ACL Data RX) */
    BOOL           bulkInFound;
    BOOL           bulkInOpen;
    volatile BOOL  bulkInPending;
    BYTE           bulkInAddr;
    USHORT         bulkInMaxPkt;
    ULONG          bulkInErrCount;
    USB_TRB        bulkInTrb;
    USB_TRB        bulkInCloseTrb;

    /* Bulk OUT (HCI ACL Data TX) */
    BOOL           bulkOutFound;
    BOOL           bulkOutOpen;
    volatile BOOL  bulkOutBusy;
    BYTE           bulkOutAddr;
    USHORT         bulkOutMaxPkt;
    USB_TRB        bulkOutTrb;
    USB_TRB        bulkOutCloseTrb;

    /* HCI Event reassembler (320 B so 257-byte EIR + 16-byte USB short-pkt padding = 272 B fits!) */
    uint8_t        evtAsm[320];
    uint16_t       evtAsmLen;
    uint16_t       evtExpectedLen;

    /* HCI ACL RX reassembler (4-byte ACL header + up to 640-byte payload) */
    uint8_t        aclAsm[BT_MAX_PKT_BYTES];
    uint16_t       aclAsmLen;
    uint16_t       aclExpectedLen;

    /* Local dongle BD_ADDR (for DS3 USB pairing) */
    BOOL           localBdValid;
    uint8_t        localBdAddr[6];
} BT_USB_CTX;

/* Minimal USB DualShock 3 pairing context (only active while DS3 is plugged into USB) */
typedef struct _BT_DS3_USB_CTX {
    volatile BOOL  active;
    volatile BOOL  pairedNotice;
    PVOID          device;
    BOOL           ep0Open;
    BYTE           step; /* 0=SET_CONFIG, 1=SET_REPORT_F5 */
    USB_CONTROL_TRB ctrlTrb;
    USB_TRB        closeTrb;
} BT_DS3_USB_CTX;

/* Xenon L2 cache-line aligned (128 B) DMA transfer buffers */
/* Sizes are whole cache lines so a cache flush never touches unrelated data (PR #1, PC850). */
__declspec(align(128)) static uint8_t g_dmaCmdBuf[384];
__declspec(align(128)) static uint8_t g_dmaIntBuf[128];
__declspec(align(128)) static uint8_t g_dmaBulkInBuf[512]; /* 512 B for USB 2.0 High-Speed BT 5.x/6.0 dongles */
__declspec(align(128)) static uint8_t g_dmaBulkOutBuf[(BT_MAX_PKT_BYTES + 127u) & ~127u];
__declspec(align(128)) static uint8_t g_dmaDs3Buf[16];

/* Write back + invalidate the buffer's cache lines around a DMA transfer */
static VOID usb_dma_sync(void* buffer, ULONG length) {
    uintptr_t line = (uintptr_t)buffer & ~(uintptr_t)127u;
    uintptr_t end  = (uintptr_t)buffer + length;
    for (; line < end; line += 128u) __dcbf(0, (void*)line);
    __sync();
}

static BT_USB_CTX        g_usb;
static BT_DS3_USB_CTX    g_ds3;
static USB_DRIVER_OBJECT g_btDriver;
static KDPC_K            g_txDpc;
static volatile BOOL     g_lastMatchIsBt = FALSE;
static volatile USHORT   g_lastMatchVid  = 0;
static volatile USHORT   g_lastMatchPid  = 0;
/* Last rejected USB device that could be a Bluetooth adapter (for the Manager's welcome wizard) */
static volatile USHORT   g_skipVid = 0, g_skipPid = 0;
static volatile BYTE     g_skipCls[4];
static volatile DWORD    g_skipTick = 0, g_matchTick = 0;

/*
 * Selective USB boot-grab for retail kernel 2.0.17559.0 (from Jacckii/Xbox360-Series-Controllers-Native):
 * Re-offers ONLY unrecognized USB ports (e.g. BT dongle plugged in before power-on) via
 * UsbdTitleDriverResetAllUnrecognizedPorts (xboxkrnl ord 890) on USBD's DPC CPU 2.
 * Already-claimed devices (like Slim/E internal USB Wi-Fi) are NOT in K_UNRECOGNIZED and stay 100% untouched!
 */
#define K17559_UNRECOGNIZED_TABLE   0x801A7FA0u
#define K17559_UNRECOGNIZED_COUNT   20u
#define K17559_USBD_TIMER_DPC       0x801721D0u
#define K17559_RESET_UNREC_ADDR     0x800D9BB8u
#define ORD_XEX_EXEC_MODULE_HANDLE  403u
#define ORD_USBD_RESET_UNRECOGNIZED 890u
#define BOOT_GRAB_CTX_SIZE          0x1000u
#define BOOT_GRAB_EVENT_OFFSET      0x1Cu

typedef VOID (*FN_USBD_RESET_UNRECOGNIZED)(PVOID Context);

__declspec(align(16)) static uint8_t g_bootGrabCtx[BOOT_GRAB_CTX_SIZE];
static KDPC_K                        g_bootGrabDpc;
static FN_USBD_RESET_UNRECOGNIZED    g_pResetAllUnrecognized = NULL;
static HANDLE*                       g_pExecModuleHandle     = NULL;
static BOOL                          g_bootGrabDone          = TRUE;
static BOOL                          g_bootGrabSwitched      = FALSE;
static HANDLE                        g_bootGrabLastTitle     = NULL;
static DWORD                         g_bootGrabStartTick     = 0;
static DWORD                         g_bootGrabStableTick    = 0;
static DWORD                         g_bootGrabLastPollTick  = 0;

/* Lock-protected static TX queues (separate CMD & ACL so ACL never blocks HCI commands!) */
static ULONG       g_txLock = 0;
static BT_PKT_SLOT g_cmdTxQ[BT_TX_QUEUE_CAP];
static ULONG       g_cmdTxHead = 0;
static ULONG       g_cmdTxTail = 0;

static BT_PKT_SLOT g_aclTxQ[BT_TX_QUEUE_CAP];
static ULONG       g_aclTxHead = 0;
static ULONG       g_aclTxTail = 0;
static BT_PKT_SLOT g_aclMediaTxQ[BT_TX_QUEUE_CAP];
static ULONG       g_aclMediaTxHead = 0;
static ULONG       g_aclMediaTxTail = 0;

static volatile LONG g_txSentEvents   = 0;
static volatile ULONG g_ctrlDoneSeq   = 0;
static volatile ULONG g_bulkOutDoneSeq = 0;

/* Lock-protected static RX queue (CPU 2 -> PASSIVE_LEVEL BTstack thread) */
static ULONG       g_rxLock = 0;
static BT_PKT_SLOT g_rxQ[BT_RX_QUEUE_CAP];
static ULONG       g_rxHead = 0;
static ULONG       g_rxTail = 0;
static volatile ULONG g_rxDrops = 0;

/* BTstack packet handler callback (invoked ONLY at PASSIVE_LEVEL from BtUsb_PollPassive!) */
static void (*g_btstackPacketHandler)(uint8_t packet_type, uint8_t* packet, uint16_t size) = NULL;
static volatile BOOL g_transportOpen = FALSE;

/* Forward declarations */
static VOID OnControlComplete(PUSB_TRB Trb, NTSTATUS Status);
static VOID OnInterruptComplete(PUSB_TRB Trb, NTSTATUS Status);
static VOID OnBulkInComplete(PUSB_TRB Trb, NTSTATUS Status);
static VOID OnBulkOutComplete(PUSB_TRB Trb, NTSTATUS Status);
static VOID PumpTxOnCpu2(VOID);

/* Push a complete HCI Event or ACL Data packet into RX queue (CPU 2 @ DISPATCH_LEVEL) */
static VOID rx_queue_push(uint8_t pktType, const uint8_t* data, uint16_t len) {
    KIRQL oldIrql;
    ULONG nextHead;

    if (len == 0 || len > BT_MAX_PKT_BYTES) {
        return;
    }

    oldIrql = KfAcquireSpinLock(&g_rxLock);
    nextHead = (g_rxHead + 1u) % BT_RX_QUEUE_CAP;
    if (nextHead != g_rxTail) {
        g_rxQ[g_rxHead].type = pktType;
        g_rxQ[g_rxHead].len  = len;
        memcpy(g_rxQ[g_rxHead].data, data, len);
        g_rxHead = nextHead;
    } else {
        g_rxDrops++;
    }
    KfReleaseSpinLock(&g_rxLock, oldIrql);
    BtWorker_Wake();
}

/* After any USB error leave the bus alone for 100 ms: with the adapter just pulled out, USBD must be able to
 * handle the removal (about 12 ms) with no new transfer from us. The worker restarts everything afterwards. */
static volatile DWORD g_usbQuietTick = 0; /* 0 = not quiet */

static VOID usb_go_quiet(VOID) {
    g_usbQuietTick = GetTickCount() | 1u;
}

static BOOL usb_quiet(VOID) {
    DWORD t = g_usbQuietTick;
    if (t == 0u) return FALSE;
    if (GetTickCount() - (t & ~1u) < 100u) return TRUE;
    g_usbQuietTick = 0u;
    return FALSE;
}

/* A failed bulk/interrupt transfer leaves its endpoint halted: USBD then accepts new transfers but never runs them.
 * Un-halting takes CLEAR_FEATURE(ENDPOINT_HALT) and then UsbdResetEndpoint, one endpoint at a time.
 * All of this runs on CPU 2 @ DISPATCH_LEVEL. */
#define HALT_INT      1u
#define HALT_BULK_IN  2u
#define HALT_BULK_OUT 4u
static volatile BYTE g_haltMask     = 0; /* endpoints waiting to be un-halted */
static volatile BYTE g_haltClearing = 0; /* the one whose CLEAR_FEATURE is in flight on EP0 */
static ULONG         g_haltFails    = 0;

/* xboxkrnl ord 892, looked up at run time: linking it could stop the plugin from loading on a kernel without it */
typedef VOID (*FN_USBD_RESET_ENDPOINT)(PVOID DeviceHandle, DWORD Endpoint);
static FN_USBD_RESET_ENDPOINT g_pResetEndpoint = NULL;

/* Arm Interrupt IN (CPU 2 @ DISPATCH_LEVEL) */
static VOID submit_interrupt_in(VOID) {
    USHORT reqLen;
    if (!g_usb.attached || g_usb.removing || !g_usb.intEpOpen || (g_haltMask & HALT_INT) || usb_quiet()) {
        return;
    }
    reqLen = g_usb.intMaxPkt;
    if (reqLen == 0 || reqLen > sizeof(g_dmaIntBuf)) {
        reqLen = 16u;
    }
    memset(g_dmaIntBuf, 0, reqLen);
    usb_dma_sync(g_dmaIntBuf, reqLen);
    g_usb.intTrb.savedEndpoint = g_usb.intTrb.endpoint;
    g_usb.intTrb.callback      = OnInterruptComplete;
    g_usb.intTrb.flags         = 1;
    g_usb.intTrb.buffer        = g_dmaIntBuf;
    g_usb.intTrb.length        = reqLen;
    g_usb.intPending           = TRUE;
    UsbdQueueAsyncTransfer(g_usb.device, &g_usb.intTrb);
}

/* Arm Bulk IN (CPU 2 @ DISPATCH_LEVEL) */
static VOID submit_bulk_in(VOID) {
    USHORT reqLen;
    if (!g_usb.attached || g_usb.removing || !g_usb.bulkInOpen || (g_haltMask & HALT_BULK_IN) || usb_quiet()) {
        return;
    }
    reqLen = g_usb.bulkInMaxPkt;
    if (reqLen == 0 || reqLen > sizeof(g_dmaBulkInBuf)) {
        reqLen = 64u;
    }
    memset(g_dmaBulkInBuf, 0, reqLen);
    usb_dma_sync(g_dmaBulkInBuf, reqLen);
    g_usb.bulkInTrb.savedEndpoint = g_usb.bulkInTrb.endpoint;
    g_usb.bulkInTrb.callback      = OnBulkInComplete;
    g_usb.bulkInTrb.flags         = 1;
    g_usb.bulkInTrb.buffer        = g_dmaBulkInBuf;
    g_usb.bulkInTrb.length        = reqLen;
    g_usb.bulkInPending           = TRUE;
    UsbdQueueAsyncTransfer(g_usb.device, &g_usb.bulkInTrb);
}

static volatile LONG g_txRetryPump = 0;      /* a transfer failed: the worker restarts the TX queues */

/* Standard request with no data on EP0. The caller owns ctrlBusy. */
static VOID send_ctrl_nodata(BYTE requestType, BYTE request, USHORT value, USHORT index) {
    g_usb.ctrlTrb.trb.savedEndpoint         = g_usb.ctrlTrb.trb.endpoint;
    g_usb.ctrlTrb.trb.callback              = OnControlComplete;
    g_usb.ctrlTrb.trb.flags                 = 1;
    g_usb.ctrlTrb.trb.buffer                = NULL;
    g_usb.ctrlTrb.trb.length                = 0;
    g_usb.ctrlTrb.setupPacket.bmRequestType = requestType;
    g_usb.ctrlTrb.setupPacket.bRequest      = request;
    g_usb.ctrlTrb.setupPacket.wValue        = bt_bswap16(value);
    g_usb.ctrlTrb.setupPacket.wIndex        = bt_bswap16(index);
    g_usb.ctrlTrb.setupPacket.wLength       = 0x0000u;
    UsbdQueueAsyncTransfer(g_usb.device, &g_usb.ctrlTrb);
}

/* Drain pending HCI Command & ACL OUT queues on CPU 2 @ DISPATCH_LEVEL */
static VOID PumpTxOnCpu2(VOID) {
    BYTE     halt = 0;
    KIRQL    oldIrql;
    uint16_t cmdLen = 0;
    uint16_t aclLen = 0;

    if (!g_usb.attached || g_usb.removing || !g_usb.ready) {
        return;
    }
    if (usb_quiet()) {
        g_txRetryPump = 1;
        return;
    }

    oldIrql = KfAcquireSpinLock(&g_txLock);

    if (!g_usb.ctrlBusy && g_usb.ctrlEpOpen) {
        g_haltClearing = 0;
        if (g_haltMask != 0) {
            halt = (g_haltMask & HALT_INT) ? HALT_INT : (g_haltMask & HALT_BULK_IN) ? HALT_BULK_IN : HALT_BULK_OUT;
            g_haltClearing = halt;
            g_usb.ctrlBusy = TRUE;
        }
    }

    if (!g_usb.ctrlBusy && g_usb.ctrlEpOpen && g_cmdTxTail != g_cmdTxHead) {
        cmdLen = g_cmdTxQ[g_cmdTxTail].len;
        if (cmdLen > sizeof(g_dmaCmdBuf)) {
            cmdLen = (uint16_t)sizeof(g_dmaCmdBuf);
        }
        memcpy(g_dmaCmdBuf, g_cmdTxQ[g_cmdTxTail].data, cmdLen);
        g_cmdTxTail = (g_cmdTxTail + 1u) % BT_TX_QUEUE_CAP;
        g_usb.ctrlBusy = TRUE;
    }

    if (!g_usb.bulkOutBusy && g_usb.bulkOutOpen && !(g_haltMask & HALT_BULK_OUT)) {
        if (g_aclTxTail != g_aclTxHead) {
            /* High-priority ACL (HID gamepads, L2CAP signaling, SDP) ALWAYS goes first! */
            aclLen = g_aclTxQ[g_aclTxTail].len;
            if (aclLen > sizeof(g_dmaBulkOutBuf)) {
                aclLen = (uint16_t)sizeof(g_dmaBulkOutBuf);
            }
            memcpy(g_dmaBulkOutBuf, g_aclTxQ[g_aclTxTail].data, aclLen);
            g_aclTxTail = (g_aclTxTail + 1u) % BT_TX_QUEUE_CAP;
            g_usb.bulkOutBusy = TRUE;
        } else if (g_aclMediaTxTail != g_aclMediaTxHead) {
            /* Low-priority ACL (A2DP media packets) drains whenever HID/Control queue is empty */
            aclLen = g_aclMediaTxQ[g_aclMediaTxTail].len;
            if (aclLen > sizeof(g_dmaBulkOutBuf)) {
                aclLen = (uint16_t)sizeof(g_dmaBulkOutBuf);
            }
            memcpy(g_dmaBulkOutBuf, g_aclMediaTxQ[g_aclMediaTxTail].data, aclLen);
            g_aclMediaTxTail = (g_aclMediaTxTail + 1u) % BT_TX_QUEUE_CAP;
            g_usb.bulkOutBusy = TRUE;
        }
    }

    KfReleaseSpinLock(&g_txLock, oldIrql);

    if (halt != 0) { /* CLEAR_FEATURE(ENDPOINT_HALT) */
        send_ctrl_nodata(0x02u, 0x01u, 0u, (halt == HALT_INT)     ? g_usb.intEpAddr
                                         : (halt == HALT_BULK_IN) ? g_usb.bulkInAddr : g_usb.bulkOutAddr);
    }

    if (cmdLen > 0) {
        usb_dma_sync(g_dmaCmdBuf, cmdLen);
        g_usb.ctrlTrb.trb.savedEndpoint         = g_usb.ctrlTrb.trb.endpoint;
        g_usb.ctrlTrb.trb.callback              = OnControlComplete;
        g_usb.ctrlTrb.trb.flags                 = 1;
        g_usb.ctrlTrb.trb.buffer                = g_dmaCmdBuf;
        g_usb.ctrlTrb.trb.length                = cmdLen;
        g_usb.ctrlTrb.setupPacket.bmRequestType = 0x20u;
        g_usb.ctrlTrb.setupPacket.bRequest      = 0x00u;
        g_usb.ctrlTrb.setupPacket.wValue        = 0x0000u;
        g_usb.ctrlTrb.setupPacket.wIndex        = 0x0000u;
        g_usb.ctrlTrb.setupPacket.wLength       = bt_bswap16(cmdLen);
        UsbdQueueAsyncTransfer(g_usb.device, &g_usb.ctrlTrb);
    }

    if (aclLen > 0) {
        usb_dma_sync(g_dmaBulkOutBuf, aclLen);
        g_usb.bulkOutTrb.savedEndpoint = g_usb.bulkOutTrb.endpoint;
        g_usb.bulkOutTrb.callback      = OnBulkOutComplete;
        g_usb.bulkOutTrb.flags         = 1;
        g_usb.bulkOutTrb.buffer        = g_dmaBulkOutBuf;
        g_usb.bulkOutTrb.length        = aclLen;
        UsbdQueueAsyncTransfer(g_usb.device, &g_usb.bulkOutTrb);
    }
}

/* One-shot USB reset of an adapter whose HCI init stalled (PR #1, now any adapter) */
static volatile BOOL g_deviceResetRequested = FALSE;
static ULONG         g_stuckResets = 0;      /* USB resets of a stuck adapter since boot */
static PVOID         g_deviceResetNode       = NULL;
static ULONG         g_deviceResetGeneration = 0;

/* Non-blocking DPC targeted to CPU 2 (TargetNumber = 3) */
static VOID UsbTxDpcRoutine(PKDPC_K Dpc, PVOID DeferredContext, PVOID SysArg1, PVOID SysArg2) {
    (void)Dpc;
    (void)DeferredContext;
    (void)SysArg1;
    (void)SysArg2;
    if (g_deviceResetRequested) {
        g_deviceResetRequested = FALSE;
        if (g_usb.attached && !g_usb.removing && g_usb.device == g_deviceResetNode &&
            g_usb.attachGen == g_deviceResetGeneration) {
            BtLog_Printf("USB RECOVERY: reinicio USB del adaptador %04X:%04X via UsbdResetDevice(dev, 1).",
                         (unsigned)g_usb.vid, (unsigned)g_usb.pid);
            UsbdResetDevice(g_usb.device, 1u);
            return; /* removal + re-enumeration own the endpoints now */
        }
    }
    if (g_usb.attached && !g_usb.removing && g_usb.ready) {
        if (g_usb.intEpOpen && !g_usb.intPending) {
            submit_interrupt_in();
        }
        if (g_usb.bulkInOpen && !g_usb.bulkInPending) {
            submit_bulk_in();
        }
    }
    PumpTxOnCpu2();
}

static volatile BOOL g_cfgZeroSent = FALSE;  /* SET_CONFIGURATION(0) in flight: SET_CONFIGURATION(1) follows */

static VOID send_set_configuration(USHORT value) {
    g_usb.ctrlBusy = TRUE;
    send_ctrl_nodata(0x00u, USB_REQ_SET_CONFIGURATION, value, 0u);
}

/* A transfer failed. Never resend from here: with the adapter just pulled out every resend fails at once, and that
 * loop at DISPATCH_LEVEL could keep USBD from ever handling the removal. The worker thread restarts the queues. */
static VOID tx_failed(const char* what, NTSTATUS status) {
    static volatile LONG errors = 0;
    LONG n = InterlockedIncrement(&errors);
    if ((n & (n - 1)) == 0) { /* 1st, 2nd, 4th, 8th... */
        BtLog_Printf("USB %s: Error status=0x%08lX (%ld desde el arranque)", what, (unsigned long)status, (long)n);
    }
    usb_go_quiet();
    g_txRetryPump = 1;
    InterlockedIncrement(&g_txSentEvents);
    BtWorker_Wake();
}

/* CLEAR_FEATURE(ENDPOINT_HALT) finished: un-halt the host side and restart the endpoint */
static VOID halt_cleared(BYTE halt, NTSTATUS status) {
    if (!NT_SUCCESS(status) || g_pResetEndpoint == NULL) {
        usb_go_quiet();
        g_txRetryPump = 1;
        if (++g_haltFails == 5u) { /* same way out as the Microsoft drivers */
            BtLog_Printf("USB HALT: el adaptador no acepta reactivar el canal (0x%08lX, reinicio USB=%d)",
                         (unsigned long)status, (int)BtUsb_RecoverStuckBoot());
        }
        BtWorker_Wake();
        return;
    }
    g_haltFails = 0;
    g_haltMask &= (BYTE)~halt;
    g_pResetEndpoint(g_usb.device, (halt == HALT_INT)     ? g_usb.intTrb.endpoint
                                 : (halt == HALT_BULK_IN) ? g_usb.bulkInTrb.endpoint : g_usb.bulkOutTrb.endpoint);
    BtLog_Printf("USB HALT: canal %s reactivado",
                 (halt == HALT_INT) ? "INT" : (halt == HALT_BULK_IN) ? "BULK IN" : "BULK OUT");
    if (halt == HALT_INT) {
        g_usb.evtAsmLen = g_usb.evtExpectedLen = 0; /* the rest of a cut packet never comes */
        submit_interrupt_in();
    } else if (halt == HALT_BULK_IN) {
        g_usb.aclAsmLen = g_usb.aclExpectedLen = 0;
        submit_bulk_in();
    }
    PumpTxOnCpu2();
}

/* Control EP0 transfer completion (CPU 2 @ DISPATCH_LEVEL) */
static VOID OnControlComplete(PUSB_TRB Trb, NTSTATUS Status) {
    (void)Trb;
    g_usb.ctrlBusy = FALSE;

    if (g_usb.removing || !g_usb.attached) {
        return;
    }

    if (g_cfgZeroSent) { /* stuck adapter: configuration restarted, whether or not it accepted the 0 */
        g_cfgZeroSent = FALSE;
        send_set_configuration(1u);
        return;
    }

    if (g_haltClearing != 0) {
        BYTE halt = g_haltClearing;
        g_haltClearing = 0;
        halt_cleared(halt, Status);
        return;
    }

    if (!NT_SUCCESS(Status)) {
        if (g_usb.ready) tx_failed("CTRL", Status);
        else BtLog_Printf("USB CTRL: SET_CONFIGURATION fallo 0x%08lX", (unsigned long)Status);
        return;
    }

    if (!g_usb.ready) {
        /* SET_CONFIGURATION(1) completed! Open INT IN, BULK IN, BULK OUT dynamically */
        NTSTATUS st;
        ULONG    interval;

        BtLog_Printf("USB CTRL: SET_CONFIGURATION(1) OK! Abriendo endpoints HCI...");

        if (!g_usb.intEpFound || !g_usb.bulkInFound || !g_usb.bulkOutFound) {
            BtLog_Printf("USB ERR: Faltan endpoints HCI (int=%d bin=%d bout=%d)",
                         (int)g_usb.intEpFound, (int)g_usb.bulkInFound, (int)g_usb.bulkOutFound);
            return;
        }

        interval = (g_usb.intInterval < 2u) ? 2u : (ULONG)g_usb.intInterval;
        st = UsbdOpenEndpoint(g_usb.device, USB_ENDPOINT_TYPE_INTERRUPT,
                              g_usb.intEpAddr, g_usb.intMaxPkt, interval,
                              &g_usb.intTrb.endpoint);
        if (!NT_SUCCESS(st)) {
            BtLog_Printf("USB ERR: UsbdOpenEndpoint(INT IN 0x%02X) fallo 0x%08lX",
                         (unsigned)g_usb.intEpAddr, (unsigned long)st);
            return;
        }
        g_usb.intEpOpen = TRUE;

        st = UsbdOpenEndpoint(g_usb.device, USB_ENDPOINT_TYPE_BULK,
                              g_usb.bulkInAddr, g_usb.bulkInMaxPkt, 0,
                              &g_usb.bulkInTrb.endpoint);
        if (!NT_SUCCESS(st)) {
            BtLog_Printf("USB ERR: UsbdOpenEndpoint(BULK IN 0x%02X) fallo 0x%08lX",
                         (unsigned)g_usb.bulkInAddr, (unsigned long)st);
            return;
        }
        g_usb.bulkInOpen = TRUE;

        st = UsbdOpenEndpoint(g_usb.device, USB_ENDPOINT_TYPE_BULK,
                              g_usb.bulkOutAddr, g_usb.bulkOutMaxPkt, 0,
                              &g_usb.bulkOutTrb.endpoint);
        if (!NT_SUCCESS(st)) {
            BtLog_Printf("USB ERR: UsbdOpenEndpoint(BULK OUT 0x%02X) fallo 0x%08lX",
                         (unsigned)g_usb.bulkOutAddr, (unsigned long)st);
            return;
        }
        g_usb.bulkOutOpen = TRUE;

        BtLog_Printf("USB EP OK: INT=0x%02X BULK_IN=0x%02X BULK_OUT=0x%02X listos para BTstack!",
                     (unsigned)g_usb.intEpAddr, (unsigned)g_usb.bulkInAddr, (unsigned)g_usb.bulkOutAddr);

        g_usb.intErrCount    = 0;
        g_usb.bulkInErrCount = 0;
        g_usb.evtAsmLen      = 0;
        g_usb.evtExpectedLen = 0;
        g_usb.aclAsmLen      = 0;
        g_usb.aclExpectedLen = 0;
        g_haltMask           = 0;
        g_haltFails          = 0;
        g_usb.ready          = TRUE;
        g_usb.attachGen++;

        submit_interrupt_in();
        submit_bulk_in();
        PumpTxOnCpu2();
        return;
    }

    /* Normal HCI Command transfer finished */
    g_ctrlDoneSeq++;
    InterlockedIncrement(&g_txSentEvents);
    BtWorker_Wake();
    PumpTxOnCpu2();
}

/* Interrupt IN transfer completion — HCI Events (CPU 2 @ DISPATCH_LEVEL) */
static VOID OnInterruptComplete(PUSB_TRB Trb, NTSTATUS Status) {
    ULONG rxLen;

    g_usb.intPending = FALSE;
    if (g_usb.removing || !g_usb.attached) {
        return;
    }

    if (!NT_SUCCESS(Status)) {
        if (Status != STATUS_CANCELLED) {
            g_haltMask |= HALT_INT;
            usb_go_quiet(); /* the worker re-arms it */
            if (g_usb.intErrCount++ < 8u) {
                BtLog_Printf("USB INT: Error status=0x%08lX (retry=%lu)",
                             (unsigned long)Status, (unsigned long)(g_usb.intErrCount - 1u));
            }
        }
        return;
    }
    g_usb.intErrCount = 0;

    rxLen = Trb->length;
    if (rxLen > sizeof(g_dmaIntBuf)) {
        rxLen = sizeof(g_dmaIntBuf);
    }

    if (rxLen > 0) {
        usb_dma_sync(g_dmaIntBuf, rxLen);
        if (g_usb.evtAsmLen == 0 && rxLen >= 2u) {
            g_usb.evtExpectedLen = (uint16_t)(2u + g_dmaIntBuf[1]);
        }
        if ((ULONG)g_usb.evtAsmLen + rxLen <= sizeof(g_usb.evtAsm)) {
            memcpy(&g_usb.evtAsm[g_usb.evtAsmLen], g_dmaIntBuf, rxLen);
            g_usb.evtAsmLen = (uint16_t)(g_usb.evtAsmLen + rxLen);
        } else {
            g_usb.intErrCount    = 0;
        g_usb.bulkInErrCount = 0;
        g_usb.evtAsmLen      = 0;
            g_usb.evtExpectedLen = 0;
        }
        if (g_usb.evtExpectedLen == 0 && g_usb.evtAsmLen >= 2u) {
            g_usb.evtExpectedLen = (uint16_t)(2u + g_usb.evtAsm[1]);
        }
        if (g_usb.evtExpectedLen >= 2u && g_usb.evtAsmLen >= g_usb.evtExpectedLen) {
            rx_queue_push(HCI_EVENT_PACKET, g_usb.evtAsm, g_usb.evtExpectedLen);
            g_usb.evtAsmLen      = 0;
            g_usb.evtExpectedLen = 0;
        }
    }

    if (!g_usb.removing && g_usb.attached && g_usb.intEpOpen) {
        submit_interrupt_in();
    }
}

/* Bulk IN transfer completion — HCI ACL Data (CPU 2 @ DISPATCH_LEVEL) */
static VOID OnBulkInComplete(PUSB_TRB Trb, NTSTATUS Status) {
    ULONG rxLen;

    g_usb.bulkInPending = FALSE;
    if (g_usb.removing || !g_usb.attached) {
        return;
    }

    if (!NT_SUCCESS(Status)) {
        if (Status != STATUS_CANCELLED) {
            g_haltMask |= HALT_BULK_IN;
            usb_go_quiet(); /* the worker re-arms it */
            if (g_usb.bulkInErrCount++ < 8u) {
                BtLog_Printf("USB BULK IN: Error status=0x%08lX (retry=%lu)",
                             (unsigned long)Status, (unsigned long)(g_usb.bulkInErrCount - 1u));
            }
        }
        return;
    }
    g_usb.bulkInErrCount = 0;

    rxLen = Trb->length;
    if (rxLen > sizeof(g_dmaBulkInBuf)) {
        rxLen = sizeof(g_dmaBulkInBuf);
    }

    if (rxLen > 0) {
        usb_dma_sync(g_dmaBulkInBuf, rxLen);
        if ((ULONG)g_usb.aclAsmLen + rxLen <= sizeof(g_usb.aclAsm)) {
            memcpy(&g_usb.aclAsm[g_usb.aclAsmLen], g_dmaBulkInBuf, rxLen);
            g_usb.aclAsmLen = (uint16_t)(g_usb.aclAsmLen + rxLen);
        } else {
            /* Oversized ACL frame guard: reset reassembler */
            g_usb.aclAsmLen      = 0;
            g_usb.aclExpectedLen = 0;
        }

        if (g_usb.aclExpectedLen == 0 && g_usb.aclAsmLen >= 4u) {
            uint16_t payloadLen = (uint16_t)((uint16_t)g_usb.aclAsm[2] | ((uint16_t)g_usb.aclAsm[3] << 8));
            g_usb.aclExpectedLen = (uint16_t)(4u + payloadLen);
            if (g_usb.aclExpectedLen > sizeof(g_usb.aclAsm)) {
                g_usb.aclAsmLen      = 0;
                g_usb.aclExpectedLen = 0;
            }
        }

        if (g_usb.aclExpectedLen >= 4u && g_usb.aclAsmLen >= g_usb.aclExpectedLen) {
            rx_queue_push(HCI_ACL_DATA_PACKET, g_usb.aclAsm, g_usb.aclExpectedLen);
            g_usb.aclAsmLen      = 0;
            g_usb.aclExpectedLen = 0;
        }
    }

    if (!g_usb.removing && g_usb.attached && g_usb.bulkInOpen) {
        submit_bulk_in();
    }
}

/* Bulk OUT transfer completion (CPU 2 @ DISPATCH_LEVEL) */
static VOID OnBulkOutComplete(PUSB_TRB Trb, NTSTATUS Status) {
    (void)Trb;
    g_usb.bulkOutBusy = FALSE;
    g_bulkOutDoneSeq++;

    if (!g_usb.removing && g_usb.attached && g_usb.ready) {
        if (!NT_SUCCESS(Status)) {
            g_haltMask |= HALT_BULK_OUT;
            tx_failed("BULK OUT", Status);
            return;
        }
        InterlockedIncrement(&g_txSentEvents);
        BtWorker_Wake();
        PumpTxOnCpu2();
    }
}

/* Clean 4-endpoint close chain on RemoveDevice: Bulk OUT -> Bulk IN -> INT IN -> EP0 */
static VOID OnCtrlCloseComplete(PUSB_TRB Trb, NTSTATUS Status) {
    PVOID dev = g_usb.device;
    KIRQL oldIrql;
    (void)Trb;

    BtLog_Printf("USB: EP0 cerrado (0x%08lX), completando RemoveDevice.", (unsigned long)Status);

    oldIrql = KfAcquireSpinLock(&g_txLock);
    g_cmdTxHead      = g_cmdTxTail      = 0;
    g_aclTxHead      = g_aclTxTail      = 0;
    g_aclMediaTxHead = g_aclMediaTxTail = 0;
    KfReleaseSpinLock(&g_txLock, oldIrql);

    g_usb.ctrlEpOpen = FALSE;
    g_usb.ctrlBusy   = FALSE;
    g_usb.attached   = FALSE;
    g_usb.ready      = FALSE;
    g_usb.removing   = FALSE;
    g_usb.device     = NULL;

    if (dev != NULL) {
        UsbdRemoveDeviceComplete(dev);
    }
}

static VOID OnIntCloseComplete(PUSB_TRB Trb, NTSTATUS Status) {
    (void)Trb;
    BtLog_Printf("USB: INT IN cerrado (0x%08lX).", (unsigned long)Status);
    g_usb.intEpOpen  = FALSE;
    g_usb.intPending = FALSE;

    if (g_usb.ctrlEpOpen && g_usb.device != NULL) {
        memset(&g_usb.ctrlCloseTrb, 0, sizeof(g_usb.ctrlCloseTrb));
        g_usb.ctrlCloseTrb.endpoint      = g_usb.ctrlTrb.trb.endpoint;
        g_usb.ctrlCloseTrb.savedEndpoint = g_usb.ctrlTrb.trb.endpoint;
        g_usb.ctrlCloseTrb.callback      = OnCtrlCloseComplete;
        UsbdQueueCloseDefaultEndpoint(g_usb.device, &g_usb.ctrlCloseTrb);
    } else {
        OnCtrlCloseComplete(&g_usb.ctrlCloseTrb, STATUS_SUCCESS);
    }
}

static VOID OnBulkInCloseComplete(PUSB_TRB Trb, NTSTATUS Status) {
    (void)Trb;
    BtLog_Printf("USB: BULK IN cerrado (0x%08lX).", (unsigned long)Status);
    g_usb.bulkInOpen    = FALSE;
    g_usb.bulkInPending = FALSE;

    if (g_usb.intEpOpen && g_usb.device != NULL) {
        memset(&g_usb.intCloseTrb, 0, sizeof(g_usb.intCloseTrb));
        g_usb.intCloseTrb.endpoint      = g_usb.intTrb.endpoint;
        g_usb.intCloseTrb.savedEndpoint = g_usb.intTrb.endpoint;
        g_usb.intCloseTrb.callback      = OnIntCloseComplete;
        UsbdQueueCloseEndpoint(g_usb.device, &g_usb.intCloseTrb);
    } else {
        OnIntCloseComplete(&g_usb.intCloseTrb, STATUS_SUCCESS);
    }
}

static VOID OnBulkOutCloseComplete(PUSB_TRB Trb, NTSTATUS Status) {
    (void)Trb;
    BtLog_Printf("USB: BULK OUT cerrado (0x%08lX).", (unsigned long)Status);
    g_usb.bulkOutOpen = FALSE;
    g_usb.bulkOutBusy = FALSE;

    if (g_usb.bulkInOpen && g_usb.device != NULL) {
        memset(&g_usb.bulkInCloseTrb, 0, sizeof(g_usb.bulkInCloseTrb));
        g_usb.bulkInCloseTrb.endpoint      = g_usb.bulkInTrb.endpoint;
        g_usb.bulkInCloseTrb.savedEndpoint = g_usb.bulkInTrb.endpoint;
        g_usb.bulkInCloseTrb.callback      = OnBulkInCloseComplete;
        UsbdQueueCloseEndpoint(g_usb.device, &g_usb.bulkInCloseTrb);
    } else {
        OnBulkInCloseComplete(&g_usb.bulkInCloseTrb, STATUS_SUCCESS);
    }
}

/* --- USBD Driver MatchDevice / AddDevice / RemoveDevice --- */
static BOOL BtMatchDevice(
    const USB_INTERFACE_DESCRIPTOR* InterfaceDesc,
    const USB_DEVICE_DESCRIPTOR*    DeviceDesc,
    PUSB_DRIVER_OBJECT              DriverObject
) {
    USHORT vid;
    USHORT pid;
    BOOL   isCsr;
    BOOL   isBtDevClass;
    BOOL   isBtIfClass;

    (void)DriverObject;
    if (DeviceDesc == NULL) {
        return FALSE;
    }

    vid = bt_bswap16(DeviceDesc->idVendor);
    pid = bt_bswap16(DeviceDesc->idProduct);

    /* Match wired USB HID controllers (DS3, DS4, DualSense, Switch Pro, Android/Generic HID) */
    if (InterfaceDesc != NULL && InterfaceDesc->bInterfaceNumber == 0 &&
        BtUsbHid_MatchDevice(vid, pid, DeviceDesc->bDeviceClass,
                             InterfaceDesc->bInterfaceClass,
                             InterfaceDesc->bInterfaceSubClass,
                             InterfaceDesc->bInterfaceProtocol)) {
        /* H2: claiming a USB HID pad while a virtual pad is bound in XAM freezes the console inside the
         * kernel (even if AddDevice refuses it at once). Leave it unclaimed and tell the user instead.
         * shortcut: blocks USB pads after any BT pad bound this boot (slots stay bound), until the root cause is found */
        if (BtXInput_AnyXamBound()) {
            BtUsbHid_NoteBlocked();
            return FALSE;
        }
        g_lastMatchIsBt = FALSE;
        g_lastMatchVid  = vid;
        g_lastMatchPid  = pid;
        return TRUE;
    }

    isCsr = (vid == BT_CSR_VID && pid == BT_CSR_PID);
    isBtDevClass = (DeviceDesc->bDeviceClass == USB_CLASS_WIRELESS &&
                    DeviceDesc->bDeviceSubClass == USB_SUBCLASS_RF_CONTROLLER &&
                    DeviceDesc->bDeviceProtocol == USB_PROTOCOL_BLUETOOTH);
    isBtIfClass = (InterfaceDesc != NULL &&
                   InterfaceDesc->bInterfaceClass == USB_CLASS_WIRELESS &&
                   InterfaceDesc->bInterfaceSubClass == USB_SUBCLASS_RF_CONTROLLER &&
                   InterfaceDesc->bInterfaceProtocol == USB_PROTOCOL_BLUETOOTH);

    if (!isCsr && !isBtDevClass && !isBtIfClass) {
        if (vid != 0x045Eu && (InterfaceDesc == NULL || InterfaceDesc->bInterfaceNumber == 0)) {
            BtLog_Printf("USB SKIP: VID=%04X PID=%04X Dev=%02X/%02X/%02X If=%02X/%02X/%02X",
                         (unsigned)vid, (unsigned)pid,
                         (unsigned)DeviceDesc->bDeviceClass,
                         (unsigned)DeviceDesc->bDeviceSubClass,
                         (unsigned)DeviceDesc->bDeviceProtocol,
                         InterfaceDesc ? (unsigned)InterfaceDesc->bInterfaceClass : 0xFFu,
                         InterfaceDesc ? (unsigned)InterfaceDesc->bInterfaceSubClass : 0xFFu,
                         InterfaceDesc ? (unsigned)InterfaceDesc->bInterfaceProtocol : 0xFFu);
            /* Wireless (E0) or vendor-specific (FF) class: likely an adapter we do not support yet
             * (e.g. Broadcom BCM20702 is FF). Xbox-protocol wired pads (FF/5D, FF/47) are not. */
            if (InterfaceDesc != NULL &&
                (DeviceDesc->bDeviceClass == 0xE0u || DeviceDesc->bDeviceClass == 0xFFu ||
                 InterfaceDesc->bInterfaceClass == 0xE0u || InterfaceDesc->bInterfaceClass == 0xFFu) &&
                InterfaceDesc->bInterfaceSubClass != 0x5Du && InterfaceDesc->bInterfaceSubClass != 0x47u) {
                g_skipVid    = vid;
                g_skipPid    = pid;
                g_skipCls[0] = DeviceDesc->bDeviceClass;
                g_skipCls[1] = InterfaceDesc->bInterfaceClass;
                g_skipCls[2] = InterfaceDesc->bInterfaceSubClass;
                g_skipCls[3] = InterfaceDesc->bInterfaceProtocol;
                g_skipTick   = GetTickCount() | 1u; /* never 0: 0 means "none seen" */
            }
        }
        return FALSE;
    }
    if (InterfaceDesc != NULL && InterfaceDesc->bInterfaceNumber != 0) {
        return FALSE;
    }
    if (g_usb.attached || g_usb.removing) {
        return FALSE;
    }

    g_lastMatchIsBt = TRUE;
    g_lastMatchVid  = vid;
    g_lastMatchPid  = pid;
    g_matchTick     = GetTickCount() | 1u;
    BtLog_Printf("USB MATCH: Dongle BT VID=%04X PID=%04X Dev=%02X/%02X/%02X If=%02X/%02X/%02X",
                 (unsigned)vid, (unsigned)pid,
                 (unsigned)DeviceDesc->bDeviceClass,
                 (unsigned)DeviceDesc->bDeviceSubClass,
                 (unsigned)DeviceDesc->bDeviceProtocol,
                 InterfaceDesc ? (unsigned)InterfaceDesc->bInterfaceClass : 0xFFu,
                 InterfaceDesc ? (unsigned)InterfaceDesc->bInterfaceSubClass : 0xFFu,
                 InterfaceDesc ? (unsigned)InterfaceDesc->bInterfaceProtocol : 0xFFu);
    return TRUE;
}

static VOID BtAddDevice(PVOID DeviceHandle) {
    PUSB_DEVICE_DESCRIPTOR   devDesc;
    PUSB_ENDPOINT_DESCRIPTOR epIntIn;
    PUSB_ENDPOINT_DESCRIPTOR epBulkIn;
    PUSB_ENDPOINT_DESCRIPTOR epBulkOut;
    NTSTATUS                 st;
    USHORT                   vid = 0;
    USHORT                   pid = 0;
    BOOL                     isBtDongle = FALSE;

    devDesc = UsbdGetDeviceDescriptor(DeviceHandle);
    if (devDesc != NULL) {
        vid = bt_bswap16(devDesc->idVendor);
        pid = bt_bswap16(devDesc->idProduct);
    }

    epIntIn   = UsbdGetEndpointDescriptor(DeviceHandle, 0, USB_ENDPOINT_TYPE_INTERRUPT, USB_DIRECTION_IN);
    epBulkIn  = UsbdGetEndpointDescriptor(DeviceHandle, 0, USB_ENDPOINT_TYPE_BULK,      USB_DIRECTION_IN);
    epBulkOut = UsbdGetEndpointDescriptor(DeviceHandle, 0, USB_ENDPOINT_TYPE_BULK,      USB_DIRECTION_OUT);

    /* Recognize BT dongles matched by CSR VID/PID, DeviceClass E0/01/01, OR Interface 0 E0/01/01 (BT 5.x/6.0)! */
    if ((vid == BT_CSR_VID && pid == BT_CSR_PID) ||
        (devDesc != NULL && devDesc->bDeviceClass == USB_CLASS_WIRELESS &&
         devDesc->bDeviceSubClass == USB_SUBCLASS_RF_CONTROLLER &&
         devDesc->bDeviceProtocol == USB_PROTOCOL_BLUETOOTH) ||
        (g_lastMatchIsBt && g_lastMatchVid == vid && g_lastMatchPid == pid &&
         epIntIn != NULL && epBulkIn != NULL && epBulkOut != NULL)) {
        isBtDongle = TRUE;
    }

    /* Route wired USB HID controllers (DS3/DS4/DualSense/Switch Pro/Generic) to bt360_usb_hid */
    if (!isBtDongle) {
        if (BtUsbHid_AddDevice(DeviceHandle, vid, pid, 0)) {
            return;
        }
        UsbdAddDeviceComplete(DeviceHandle, (NTSTATUS)0xC0000001L);
        return;
    }

    /* Preserve attachGen and localBdAddr across hot-plug cycles */
    {
        ULONG   prevGen   = g_usb.attachGen;
        BOOL    bdValid   = g_usb.localBdValid;
        uint8_t bdSave[6];
        memcpy(bdSave, g_usb.localBdAddr, 6);
        memset(&g_usb, 0, sizeof(g_usb));
        g_usb.attachGen    = prevGen;
        g_usb.localBdValid = bdValid;
        memcpy(g_usb.localBdAddr, bdSave, 6);
    }

    g_usb.attached = TRUE;
    g_usb.device   = DeviceHandle;
    g_usb.speed    = UsbdGetDeviceSpeed(DeviceHandle);

    if (devDesc != NULL) {
        g_usb.vid       = vid;
        g_usb.pid       = pid;
        g_usb.bcdDevice = bt_bswap16(devDesc->bcdDevice);
        BtLog_Printf("USB ADD: dev=%p speed=%lu VID=%04X PID=%04X REV=%04X",
                     DeviceHandle, (unsigned long)g_usb.speed,
                     (unsigned)g_usb.vid, (unsigned)g_usb.pid, (unsigned)g_usb.bcdDevice);
    }

    if (epIntIn != NULL) {
        g_usb.intEpFound  = TRUE;
        g_usb.intEpAddr   = epIntIn->bEndpointAddress;
        g_usb.intMaxPkt   = (USHORT)(bt_bswap16(epIntIn->wMaxPacketSize) & 0x07FFu);
        g_usb.intInterval = epIntIn->bInterval;
    }
    if (epBulkIn != NULL) {
        g_usb.bulkInFound  = TRUE;
        g_usb.bulkInAddr   = epBulkIn->bEndpointAddress;
        g_usb.bulkInMaxPkt = (USHORT)(bt_bswap16(epBulkIn->wMaxPacketSize) & 0x07FFu);
    }
    if (epBulkOut != NULL) {
        g_usb.bulkOutFound  = TRUE;
        g_usb.bulkOutAddr   = epBulkOut->bEndpointAddress;
        g_usb.bulkOutMaxPkt = (USHORT)(bt_bswap16(epBulkOut->wMaxPacketSize) & 0x07FFu);
    }

    st = UsbdOpenDefaultEndpoint(DeviceHandle, &g_usb.ctrlTrb.trb.endpoint);
    if (!NT_SUCCESS(st)) {
        BtLog_Printf("USB ERR: UsbdOpenDefaultEndpoint fallo 0x%08lX", (unsigned long)st);
        g_usb.attached = FALSE;
        g_usb.device   = NULL;
        UsbdAddDeviceComplete(DeviceHandle, st);
        return;
    }

    g_usb.ctrlEpOpen = TRUE;
    UsbdAddDeviceComplete(DeviceHandle, STATUS_SUCCESS);

    /* From the 2nd recovery on, a plain port reset was not enough: restart the configuration too */
    g_haltClearing = 0;
    g_cfgZeroSent = (g_stuckResets >= 2u) ? TRUE : FALSE;
    send_set_configuration(g_cfgZeroSent ? 0u : 1u);
}

static VOID BtRemoveDevice(PVOID DeviceHandle) {
    if (BtUsbHid_RemoveDevice(DeviceHandle)) {
        return;
    }

    if (DeviceHandle != g_usb.device) {
        UsbdRemoveDeviceComplete(DeviceHandle);
        return;
    }

    BtLog_Printf("USB REMOVE: Dongle Bluetooth desconectado (dev=%p).", DeviceHandle);
    g_usb.removing = TRUE;
    g_usb.ready    = FALSE;

    if (g_usb.intPending) {
        UsbdCancelAsyncTransfer(&g_usb.intTrb);
    }
    if (g_usb.bulkInPending) {
        UsbdCancelAsyncTransfer(&g_usb.bulkInTrb);
    }

    if (g_usb.bulkOutOpen) {
        memset(&g_usb.bulkOutCloseTrb, 0, sizeof(g_usb.bulkOutCloseTrb));
        g_usb.bulkOutCloseTrb.endpoint      = g_usb.bulkOutTrb.endpoint;
        g_usb.bulkOutCloseTrb.savedEndpoint = g_usb.bulkOutTrb.endpoint;
        g_usb.bulkOutCloseTrb.callback      = OnBulkOutCloseComplete;
        UsbdQueueCloseEndpoint(DeviceHandle, &g_usb.bulkOutCloseTrb);
    } else {
        OnBulkOutCloseComplete(&g_usb.bulkOutCloseTrb, STATUS_SUCCESS);
    }
}

/* --- BTstack hci_transport_t implementation (called strictly at PASSIVE_LEVEL!) --- */
static void xb360_transport_init(const void* config) {
    (void)config;
}

static int xb360_transport_open(void) {
    g_transportOpen = TRUE;
    return 0;
}

static int xb360_transport_close(void) {
    g_transportOpen = FALSE;
    return 0;
}

static void xb360_transport_register_packet_handler(void (*handler)(uint8_t packet_type, uint8_t* packet, uint16_t size)) {
    g_btstackPacketHandler = handler;
}

static int xb360_transport_can_send_packet_now(uint8_t packet_type) {
    KIRQL oldIrql;
    int   canSend = 0;

    if (!g_usb.ready || g_usb.removing) {
        return 0;
    }

    oldIrql = KfAcquireSpinLock(&g_txLock);
    if (packet_type == HCI_COMMAND_DATA_PACKET) {
        canSend = (((g_cmdTxHead + 1u) % BT_TX_QUEUE_CAP) != g_cmdTxTail) ? 1 : 0;
    } else if (packet_type == HCI_ACL_DATA_PACKET) {
        /* Never let low-priority A2DP media queue stall high-priority HID/L2CAP signaling */
        canSend = (((g_aclTxHead + 1u) % BT_TX_QUEUE_CAP) != g_aclTxTail) ? 1 : 0;
    }
    KfReleaseSpinLock(&g_txLock, oldIrql);
    return canSend;
}

static int xb360_transport_send_packet(uint8_t packet_type, uint8_t* packet, int size) {
    KIRQL oldIrql;
    ULONG nextHead;
    int   rc = -1;

    if (!g_usb.ready || g_usb.removing || packet == NULL || size <= 0 || size > (int)BT_MAX_PKT_BYTES) {
        return -1;
    }

    oldIrql = KfAcquireSpinLock(&g_txLock);
    if (packet_type == HCI_COMMAND_DATA_PACKET) {
        nextHead = (g_cmdTxHead + 1u) % BT_TX_QUEUE_CAP;
        if (nextHead != g_cmdTxTail) {
            g_cmdTxQ[g_cmdTxHead].type = packet_type;
            g_cmdTxQ[g_cmdTxHead].len  = (uint16_t)size;
            memcpy(g_cmdTxQ[g_cmdTxHead].data, packet, (size_t)size);
            g_cmdTxHead = nextHead;
            rc = 0;
        }
    } else if (packet_type == HCI_ACL_DATA_PACKET) {
        /* Route large A2DP media payloads (>= 160 B) to low-priority media queue so HID/Control preempts! */
        if (size >= 160) {
            nextHead = (g_aclMediaTxHead + 1u) % BT_TX_QUEUE_CAP;
            if (nextHead != g_aclMediaTxTail) {
                g_aclMediaTxQ[g_aclMediaTxHead].type = packet_type;
                g_aclMediaTxQ[g_aclMediaTxHead].len  = (uint16_t)size;
                memcpy(g_aclMediaTxQ[g_aclMediaTxHead].data, packet, (size_t)size);
                g_aclMediaTxHead = nextHead;
                rc = 0;
            }
        } else {
            nextHead = (g_aclTxHead + 1u) % BT_TX_QUEUE_CAP;
            if (nextHead != g_aclTxTail) {
                g_aclTxQ[g_aclTxHead].type = packet_type;
                g_aclTxQ[g_aclTxHead].len  = (uint16_t)size;
                memcpy(g_aclTxQ[g_aclTxHead].data, packet, (size_t)size);
                g_aclTxHead = nextHead;
                rc = 0;
            }
        }
    }
    KfReleaseSpinLock(&g_txLock, oldIrql);

    if (rc == 0) {
        /* Non-blocking dispatch to CPU 2 (TargetNumber = 3) — NO KeCallAndWaitForDpcRoutine! */
        KeInsertQueueDpc(&g_txDpc, NULL, NULL);
    }
    return rc;
}

static const hci_transport_t g_xb360Transport = {
    "usb_xb360",
    xb360_transport_init,
    xb360_transport_open,
    xb360_transport_close,
    xb360_transport_register_packet_handler,
    xb360_transport_can_send_packet_now,
    xb360_transport_send_packet,
    NULL, /* set_baudrate */
    NULL, /* reset_link */
    NULL  /* set_sco_config */
};

/*
 * Apply UsbdSecPatch security descriptor bypasses ONLY — NEVER call UsbdPowerDown()/UsbdDriverEntry()!
 * Resetting USBD via UsbdDriverEntry() wipes already-registered XAM/XNet USB class drivers (such as
 * the Xbox 360 Slim/E internal Wi-Fi module and Phat USB Wi-Fi adapter), breaking Wi-Fi completely.
 */
static VOID apply_usbd_sec_patch_safe(VOID) {
    BOOL isDevkit;
    WORD build = (XboxKrnlVersion != NULL) ? XboxKrnlVersion->Build : 0;

    if (build != 17559u && build != 17489u) {
        return;
    }

    isDevkit = (*(volatile uint32_t*)0x8010D334u == 0u) ? TRUE : FALSE;
    if (isDevkit) {
        *(volatile DWORD*)0x80116298u = 0x48000018u;
        *(volatile DWORD*)0x801132A4u = 0x48000018u;
        BtDetour_FlushRange((void*)0x80116298u, 1u);
        BtDetour_FlushRange((void*)0x801132A4u, 1u);
    } else if (build == 17559u) {
        *(volatile DWORD*)0x800E05E4u = 0x48000018u;
        *(volatile DWORD*)0x800DD8E0u = 0x48000018u;
        BtDetour_FlushRange((void*)0x800E05E4u, 1u);
        BtDetour_FlushRange((void*)0x800DD8E0u, 1u);
    } else {
        return;
    }

    BtLog_Printf("USBD: UsbdSecPatch aplicado (sin reiniciar bus USB -> Wi-Fi Slim intacto).");
}

/* DPC callback on USBD's processor (CPU 2): invokes kernel ord 890 asynchronously */
static VOID UsbBootGrabDpcRoutine(PKDPC_K Dpc, PVOID DeferredContext, PVOID SysArg1, PVOID SysArg2) {
    (void)Dpc;
    (void)SysArg1;
    (void)SysArg2;
    if (g_pResetAllUnrecognized != NULL && DeferredContext != NULL) {
        g_pResetAllUnrecognized(DeferredContext);
    }
}

static PVOID find_unrecognized_usb_node(VOID) {
    ULONG i;
    for (i = 0; i < K17559_UNRECOGNIZED_COUNT; i++) {
        PVOID node = *(PVOID volatile*)(uintptr_t)(K17559_UNRECOGNIZED_TABLE + i * 8u);
        if (node != NULL) {
            return node;
        }
    }
    return NULL;
}

static VOID init_boot_grab_safe(VOID) {
    HANDLE hKrnl = NULL;
    PVOID  pReset = NULL;
    PVOID  pExec  = NULL;
    BOOL   isDevkit;
    WORD   build = (XboxKrnlVersion != NULL) ? XboxKrnlVersion->Build : 0;
    BYTE   usbdTarget = 3u;

    g_pResetAllUnrecognized = NULL;
    g_pExecModuleHandle     = NULL;
    g_bootGrabDone          = TRUE;

    if (build != 17559u) {
        return;
    }
    isDevkit = (*(volatile uint32_t*)0x8010D334u == 0u) ? TRUE : FALSE;
    if (isDevkit) {
        return;
    }
    if (!NT_SUCCESS(XexGetModuleHandle("xboxkrnl.exe", &hKrnl)) || hKrnl == NULL) {
        return;
    }

    /* Verify exact retail 17559 UsbdTitleDriverResetAllUnrecognizedPorts address & PPC prologue */
    if (NT_SUCCESS(XexGetProcedureAddress(hKrnl, ORD_USBD_RESET_UNRECOGNIZED, &pReset)) &&
        (uintptr_t)pReset == (uintptr_t)K17559_RESET_UNREC_ADDR) {
        const uint32_t* insn = (const uint32_t*)pReset;
        if (insn[0] == 0x7D8802A6u && insn[1] == 0x4803300Du) {
            g_pResetAllUnrecognized = (FN_USBD_RESET_UNRECOGNIZED)(uintptr_t)pReset;
        }
    }
    if (g_pResetAllUnrecognized == NULL) {
        BtLog_Printf("USBD BOOT-GRAB: Rutina ord 890 no coincide con retail 17559 -> omitido.");
        return;
    }

    if (NT_SUCCESS(XexGetProcedureAddress(hKrnl, ORD_XEX_EXEC_MODULE_HANDLE, &pExec)) && pExec != NULL) {
        g_pExecModuleHandle = (HANDLE*)pExec;
    }

    if (*(volatile USHORT*)(uintptr_t)K17559_USBD_TIMER_DPC == 0x0013u) {
        BYTE t = *(volatile BYTE*)(uintptr_t)(K17559_USBD_TIMER_DPC + 3u);
        if (t >= 1u && t <= 6u) {
            usbdTarget = t;
        }
    }

    KeInitializeDpc(&g_bootGrabDpc, UsbBootGrabDpcRoutine, g_bootGrabCtx);
    g_bootGrabDpc.TargetNumber = usbdTarget;

    g_bootGrabStartTick    = GetTickCount();
    g_bootGrabStableTick   = g_bootGrabStartTick;
    g_bootGrabLastPollTick = g_bootGrabStartTick;
    g_bootGrabLastTitle    = (g_pExecModuleHandle != NULL) ? *g_pExecModuleHandle : NULL;
    g_bootGrabSwitched     = FALSE;
    g_bootGrabDone         = FALSE;

    BtLog_Printf("USBD BOOT-GRAB: Armado (retail 17559 ord 890 OK, USBD target=%u) -> detectara dongle sin reconectar!",
                 (unsigned)usbdTarget);
}

static VOID boot_grab_tick_passive(VOID) {
    DWORD now;
    PVOID node;

    if (g_bootGrabDone) {
        return;
    }
    if (g_usb.attached || g_usb.ready) {
        g_bootGrabDone = TRUE;
        return;
    }

    now = GetTickCount();
    if ((now - g_bootGrabLastPollTick) < 100u) {
        return;
    }
    g_bootGrabLastPollTick = now;

    if (g_pExecModuleHandle != NULL) {
        HANDLE curTitle = *g_pExecModuleHandle;
        if (curTitle != g_bootGrabLastTitle) {
            g_bootGrabLastTitle  = curTitle;
            g_bootGrabSwitched   = TRUE;
            g_bootGrabStableTick = now;
            return;
        }
    }

    /* Wait until the initial title switch settles (5s), or 12s if no switch occurred */
    if (g_bootGrabSwitched) {
        if ((now - g_bootGrabStableTick) < 5000u) {
            return;
        }
    } else {
        if ((now - g_bootGrabStartTick) < 12000u) {
            return;
        }
    }

    g_bootGrabDone = TRUE;
    node = find_unrecognized_usb_node();
    if (node == NULL) {
        BtLog_Printf("USBD BOOT-GRAB: Sin dispositivos USB sin driver en tabla del kernel (0x801A7FA0).");
        return;
    }

    memset(g_bootGrabCtx, 0, sizeof(g_bootGrabCtx));
    KeInitializeEvent((PVOID)(g_bootGrabCtx + BOOT_GRAB_EVENT_OFFSET), 0u, FALSE);
    __lwsync();

    BtLog_Printf("USBD BOOT-GRAB: Dispositivo USB aparcado (node=%p, switched=%d) -> re-ofreciendo via ord 890 (Wi-Fi intacto)!",
                 node, (int)g_bootGrabSwitched);
    KeInsertQueueDpc(&g_bootGrabDpc, NULL, NULL);
}

/* --- Public API --- */
VOID BtUsb_RegisterDriver(VOID) {
    HANDLE hKrnl = NULL;

    memset(&g_usb, 0, sizeof(g_usb));
    memset(&g_ds3, 0, sizeof(g_ds3));
    memset(&g_btDriver, 0, sizeof(g_btDriver));

    BtUsbHid_Init();

    /* Initialize static non-blocking KDPC targeted to CPU 2 (TargetNumber = 2 + 1 = 3) */
    KeInitializeDpc(&g_txDpc, UsbTxDpcRoutine, NULL);
    g_txDpc.TargetNumber = 3u;

    g_btDriver.ListEntry.Flink = NULL;
    g_btDriver.ListEntry.Blink = NULL;
    g_btDriver.Flags           = 0x00020000u;
    g_btDriver.AddDevice       = BtAddDevice;
    g_btDriver.RemoveDevice    = BtRemoveDevice;
    g_btDriver.MatchDevice     = BtMatchDevice;
    g_btDriver.OptionalNotify  = NULL;

    if (!NT_SUCCESS(XexGetModuleHandle("xboxkrnl.exe", &hKrnl)) || hKrnl == NULL ||
        !NT_SUCCESS(XexGetProcedureAddress(hKrnl, 892u, (PVOID*)&g_pResetEndpoint))) {
        g_pResetEndpoint = NULL;
    }
    BtLog_Printf("USB HALT: UsbdResetEndpoint=%p", (PVOID)(uintptr_t)g_pResetEndpoint);

    /* Apply UsbdSecPatch without resetting USBD (Wi-Fi stays 100% functional) and arm selective boot-grab */
    apply_usbd_sec_patch_safe();
    BtLog_Printf("USBD: Registrando driver BT360 (Bluetooth HCI + Mandos USB HID, Wi-Fi Slim seguro)...");
    UsbdRegisterDriverObject(&g_btDriver);
    BtLog_Printf("USBD: Driver registrado OK!");
    init_boot_grab_safe();
}

const hci_transport_t* BtUsb_GetTransport(VOID) {
    return &g_xb360Transport;
}

BOOL BtUsb_IsDongleReady(VOID) {
    return g_usb.ready;
}

/* H1 diagnostics: once a second, flag an EP0 or bulk OUT transfer that stayed busy with no completion
 * (a stuck transfer would make the remove-time endpoint close hang). Logs only on change. Worker only. */
VOID BtUsb_LogStuckTransfers(VOID) {
    static DWORD lastTick = 0;
    static ULONG lastCtrlSeq = 0, lastOutSeq = 0;
    static BOOL  lastCtrlStuck = FALSE, lastOutStuck = FALSE;
    DWORD now = GetTickCount();
    BOOL  ctrlStuck, outStuck;

    if (!g_usb.ready || (now - lastTick) < 1000u) {
        return;
    }
    lastTick  = now;
    ctrlStuck = g_usb.ctrlBusy && g_ctrlDoneSeq == lastCtrlSeq;
    outStuck  = g_usb.bulkOutBusy && g_bulkOutDoneSeq == lastOutSeq;
    lastCtrlSeq = g_ctrlDoneSeq;
    lastOutSeq  = g_bulkOutDoneSeq;
    if (ctrlStuck != lastCtrlStuck || outStuck != lastOutStuck) {
        lastCtrlStuck = ctrlStuck;
        lastOutStuck  = outStuck;
        BtLog_Printf("H1 USB: EP0 atascado=%d BULK OUT atascado=%d (cmdQ=%lu aclQ=%lu mediaQ=%lu)",
                     (int)ctrlStuck, (int)outStuck,
                     (unsigned long)((g_cmdTxHead - g_cmdTxTail + BT_TX_QUEUE_CAP) % BT_TX_QUEUE_CAP),
                     (unsigned long)((g_aclTxHead - g_aclTxTail + BT_TX_QUEUE_CAP) % BT_TX_QUEUE_CAP),
                     (unsigned long)((g_aclMediaTxHead - g_aclMediaTxTail + BT_TX_QUEUE_CAP) % BT_TX_QUEUE_CAP));
    }
}

/* H1 trace heartbeat: adapter state as the worker sees it */
VOID BtUsb_LogTraceState(ULONG virtualReads) {
    BtLog_Printf("H1 TRACE: att=%d rem=%d ready=%d int=%d/%lu bulkIn=%d/%lu bulkOut=%d ctrl=%d xamReads=%lu",
                 (int)g_usb.attached, (int)g_usb.removing, (int)g_usb.ready,
                 (int)g_usb.intPending, (unsigned long)g_usb.intErrCount,
                 (int)g_usb.bulkInPending, (unsigned long)g_usb.bulkInErrCount,
                 (int)g_usb.bulkOutBusy, (int)g_usb.ctrlBusy, (unsigned long)virtualReads);
}

BOOL BtUsb_RecoverStuckBoot(VOID) {
    if (g_stuckResets >= 3u || !g_usb.ready) return FALSE; /* a dongle that still fails stays off instead of looping */
    g_stuckResets++;
    g_deviceResetNode       = g_usb.device;
    g_deviceResetGeneration = g_usb.attachGen;
    g_deviceResetRequested  = TRUE;
    KeInsertQueueDpc(&g_txDpc, NULL, NULL);
    return TRUE;
}

/* An adapter plugged in before power-on is only taken over on retail kernel 17559: elsewhere it has to be replugged */
BOOL BtUsb_NeedsReplug(VOID) {
    return (g_pResetAllUnrecognized == NULL && g_usb.attachGen == 0u && !g_usb.attached) ? TRUE : FALSE;
}

ULONG BtUsb_GetAttachGeneration(VOID) {
    return g_usb.attachGen;
}

VOID BtUsb_GetDongleInfo(USHORT* vid, USHORT* pid, USHORT* rev, BYTE* epInt, BYTE* epBulkIn, BYTE* epBulkOut) {
    if (vid)       *vid       = g_usb.vid;
    if (pid)       *pid       = g_usb.pid;
    if (rev)       *rev       = g_usb.bcdDevice;
    if (epInt)     *epInt     = g_usb.intEpAddr;
    if (epBulkIn)  *epBulkIn  = g_usb.bulkInAddr;
    if (epBulkOut) *epBulkOut = g_usb.bulkOutAddr;
}

VOID BtUsb_GetDiagInfo(USHORT* skipVid, USHORT* skipPid, BYTE skipCls[4], DWORD* skipTick, DWORD* matchTick) {
    *skipVid   = g_skipVid;
    *skipPid   = g_skipPid;
    skipCls[0] = g_skipCls[0]; skipCls[1] = g_skipCls[1]; skipCls[2] = g_skipCls[2]; skipCls[3] = g_skipCls[3];
    *skipTick  = g_skipTick;
    *matchTick = g_matchTick;
}

VOID BtUsb_SetLocalBdAddr(const uint8_t bdAddr[6]) {
    if (bdAddr != NULL) {
        memcpy(g_usb.localBdAddr, bdAddr, 6);
        g_usb.localBdValid = TRUE;
        BtUsbHid_SetLocalBtAddr(bdAddr, TRUE);
    }
}

BOOL BtUsb_ConsumeDs3PairedFlag(VOID) {
    if (g_ds3.pairedNotice) {
        g_ds3.pairedNotice = FALSE;
        return TRUE;
    }
    return FALSE;
}

VOID BtUsb_PollPassive(VOID) {
    static const uint8_t pktSentEvent[2] = { HCI_EVENT_TRANSPORT_PACKET_SENT, 0 };
    static BT_PKT_SLOT   localPkt;
    KIRQL       oldIrql;
    BOOL        hasPkt;
    LONG        sentCount;
    int         budget = 32;

    /* 0. Selective boot-grab of already-plugged USB BT dongle (must run even before transport opens!) */
    boot_grab_tick_passive();

    if (!g_transportOpen || g_btstackPacketHandler == NULL) {
        return;
    }

    /* 1. Drain RX packets from CPU 2 into BTstack */
    while (budget-- > 0) {
        hasPkt = FALSE;
        oldIrql = KfAcquireSpinLock(&g_rxLock);
        if (g_rxTail != g_rxHead) {
            localPkt.type = g_rxQ[g_rxTail].type;
            localPkt.len  = g_rxQ[g_rxTail].len;
            memcpy(localPkt.data, g_rxQ[g_rxTail].data, localPkt.len);
            g_rxTail = (g_rxTail + 1u) % BT_RX_QUEUE_CAP;
            hasPkt = TRUE;
        }
        KfReleaseSpinLock(&g_rxLock, oldIrql);

        if (!hasPkt) {
            break;
        }

        /* CSR8510 REV_2520 quirk logging on non-zero Command Complete / Status and raw Inquiry events */
        if (localPkt.type == HCI_EVENT_PACKET && localPkt.len >= 3u) {
            uint8_t evt = localPkt.data[0];
            BtRtk_OnHciEvent(localPkt.data, localPkt.len);
            /* Controller identity: HCI_Read_Local_Version_Information (0x1001) and, on Realtek, the vendor
               Read ROM Version (0xFC6D) - which chip and firmware the dongle has, as Linux btrtl picks them. */
            if (evt == 0x0Eu && localPkt.len >= 14u && localPkt.data[3] == 0x01u && localPkt.data[4] == 0x10u) {
                BtLog_Printf("HCI VERSION: status=0x%02X hci_ver=0x%02X hci_rev=0x%04X lmp_ver=0x%02X manuf=0x%04X lmp_subver=0x%04X",
                             (unsigned)localPkt.data[5], (unsigned)localPkt.data[6],
                             (unsigned)(localPkt.data[7] | (localPkt.data[8] << 8)), (unsigned)localPkt.data[9],
                             (unsigned)(localPkt.data[10] | (localPkt.data[11] << 8)),
                             (unsigned)(localPkt.data[12] | (localPkt.data[13] << 8)));
            } else if (evt == 0x0Eu && localPkt.len >= 6u && localPkt.data[3] == 0x6Du && localPkt.data[4] == 0xFCu) {
                BtLog_Printf("HCI RTK ROM VERSION: status=0x%02X rom_version=%u (len=%u)",
                             (unsigned)localPkt.data[5], (unsigned)(localPkt.len >= 7u ? localPkt.data[6] : 0xFFu),
                             (unsigned)localPkt.len);
            } else if (evt == 0x01u && localPkt.len >= 3u) {
                BtLog_Printf("HCI INQUIRY COMPLETE: status=0x%02X", (unsigned)localPkt.data[2]);
            }
            if (evt == 0x0Eu && localPkt.len >= 6u && localPkt.data[5] != 0x00u) {
                uint16_t op = (uint16_t)((uint16_t)localPkt.data[3] | ((uint16_t)localPkt.data[4] << 8));
                BtLog_Printf("HCI QUIRK: Command_Complete op=0x%04X status=0x%02X",
                             (unsigned)op, (unsigned)localPkt.data[5]);
            } else if (evt == 0x0Fu && localPkt.len >= 6u && localPkt.data[2] != 0x00u) {
                uint16_t op = (uint16_t)((uint16_t)localPkt.data[4] | ((uint16_t)localPkt.data[5] << 8));
                BtLog_Printf("HCI QUIRK: Command_Status op=0x%04X status=0x%02X",
                             (unsigned)op, (unsigned)localPkt.data[2]);
            } else if (evt == 0x02u || evt == 0x22u || evt == 0x2Fu) {
                BtLog_Printf("HCI RAW INQ: evt=0x%02X len=%u num=%u [%02X %02X %02X %02X %02X %02X]",
                             (unsigned)evt, (unsigned)localPkt.len, (unsigned)localPkt.data[2],
                             (unsigned)(localPkt.len > 3 ? localPkt.data[3] : 0),
                             (unsigned)(localPkt.len > 4 ? localPkt.data[4] : 0),
                             (unsigned)(localPkt.len > 5 ? localPkt.data[5] : 0),
                             (unsigned)(localPkt.len > 6 ? localPkt.data[6] : 0),
                             (unsigned)(localPkt.len > 7 ? localPkt.data[7] : 0),
                             (unsigned)(localPkt.len > 8 ? localPkt.data[8] : 0));
            }
        }

        g_btstackPacketHandler(localPkt.type, localPkt.data, localPkt.len);
    }

    /* 2. Notify BTstack of completed TX packets */
    sentCount = InterlockedExchange(&g_txSentEvents, 0);
    if (sentCount > 0) {
        g_btstackPacketHandler(HCI_EVENT_PACKET, (uint8_t*)pktSentEvent, sizeof(pktSentEvent));
    }
    if (!usb_quiet() && InterlockedExchange(&g_txRetryPump, 0) != 0) {
        KeInsertQueueDpc(&g_txDpc, NULL, NULL);
    }

    /* 3. Passive watchdog: recover genuinely stuck ctrlBusy / bulkOutBusy (ONLY if 0 completions for 1500 ms!) */
    if (g_usb.attached && !g_usb.removing && g_usb.ready) {
        static DWORD ctrlBusySince = 0;
        static ULONG lastCtrlSeq   = 0;
        static DWORD bulkBusySince = 0;
        static ULONG lastBulkSeq   = 0;
        DWORD now = GetTickCount();

        if (g_usb.ctrlBusy) {
            ULONG curSeq = g_ctrlDoneSeq;
            if (ctrlBusySince == 0u || curSeq != lastCtrlSeq) {
                ctrlBusySince = now ? now : 1u;
                lastCtrlSeq   = curSeq;
            } else if ((now - ctrlBusySince) >= 1500u) {
                ctrlBusySince = 0u;
                oldIrql = KfAcquireSpinLock(&g_txLock);
                g_usb.ctrlBusy = FALSE;
                KfReleaseSpinLock(&g_txLock, oldIrql);
                BtLog_Printf("USB WATCHDOG: EP0 ctrlBusy recuperado tras cambio de titulo!");
                g_btstackPacketHandler(HCI_EVENT_PACKET, (uint8_t*)pktSentEvent, sizeof(pktSentEvent));
                KeInsertQueueDpc(&g_txDpc, NULL, NULL);
            }
        } else {
            ctrlBusySince = 0u;
        }

        if (g_usb.bulkOutBusy) {
            ULONG curSeq = g_bulkOutDoneSeq;
            if (bulkBusySince == 0u || curSeq != lastBulkSeq) {
                bulkBusySince = now ? now : 1u;
                lastBulkSeq   = curSeq;
            } else if ((now - bulkBusySince) >= 1500u) {
                bulkBusySince = 0u;
                oldIrql = KfAcquireSpinLock(&g_txLock);
                g_usb.bulkOutBusy = FALSE;
                KfReleaseSpinLock(&g_txLock, oldIrql);
                BtLog_Printf("USB WATCHDOG: BulkOut recuperado tras cambio de titulo!");
                g_btstackPacketHandler(HCI_EVENT_PACKET, (uint8_t*)pktSentEvent, sizeof(pktSentEvent));
                KeInsertQueueDpc(&g_txDpc, NULL, NULL);
            }
        } else {
            bulkBusySince = 0u;
        }

        if (!usb_quiet() && ((!g_usb.intPending && g_usb.intEpOpen) || (!g_usb.bulkInPending && g_usb.bulkInOpen))) {
            KeInsertQueueDpc(&g_txDpc, NULL, NULL);
        }
    }
}
