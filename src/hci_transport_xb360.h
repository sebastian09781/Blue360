#ifndef BT360_HCI_TRANSPORT_XB360_H
#define BT360_HCI_TRANSPORT_XB360_H

#include <xtl.h>
#include <stdint.h>
#include "hci_transport.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Register Xbox 360 USBD Bluetooth driver (EP0 + INT IN + BULK IN + BULK OUT + DS3 USB pairing) */
VOID BtUsb_RegisterDriver(VOID);

/* Return BTstack hci_transport_t singleton backed by static queues + non-blocking CPU 2 KDPC */
const hci_transport_t* BtUsb_GetTransport(VOID);

/* Query dongle attachment & hot-plug generation (polled by PASSIVE_LEVEL worker thread) */
BOOL BtUsb_IsDongleReady(VOID);
VOID BtUsb_LogStuckTransfers(VOID); /* H1 diagnostics */
VOID BtUsb_LogTraceState(ULONG virtualReads); /* H1 trace heartbeat */
ULONG BtUsb_GetAttachGeneration(VOID);
BOOL BtUsb_RecoverStuckBoot(VOID); /* USB reset of an adapter stuck in HCI init, 3 per boot; TRUE if requested */
BOOL BtUsb_NeedsReplug(VOID); /* this kernel cannot take over an adapter plugged in before power-on, and none came since */
VOID BtUsb_GetDongleInfo(USHORT* vid, USHORT* pid, USHORT* rev, BYTE* epInt, BYTE* epBulkIn, BYTE* epBulkOut);
/* Last rejected adapter-like USB device and when the last BT dongle matched (ticks, 0 = never) */
VOID BtUsb_GetDiagInfo(USHORT* skipVid, USHORT* skipPid, BYTE skipCls[4], DWORD* skipTick, DWORD* matchTick);

/* Store local dongle BD_ADDR (big-endian standard display order) for DS3 USB pairing */
VOID BtUsb_SetLocalBdAddr(const uint8_t bdAddr[6]);
BOOL BtUsb_ConsumeDs3PairedFlag(VOID);

/* Pump RX packets & TX-complete events into BTstack (called strictly at PASSIVE_LEVEL!) */
VOID BtUsb_PollPassive(VOID);

#ifdef __cplusplus
}
#endif

#endif /* BT360_HCI_TRANSPORT_XB360_H */
