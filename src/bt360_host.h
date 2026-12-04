#ifndef BT360_HOST_H
#define BT360_HOST_H

#include <xtl.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize BTstack host module structures (call once at PASSIVE_LEVEL before worker loop) */
VOID BtHost_Init(VOID);

/* Periodic PASSIVE_LEVEL tick: manages hot-plug, scan timer, combo trigger, IPC queue & rumble */
VOID BtHost_TickPassive(VOID);
BOOL BtHost_QueuePadPowerOff(const uint8_t addr[6]);

/* Returns TRUE when at least one Bluetooth gamepad (Classic or BLE) is connected */
BOOL BtHost_HasConnectedBtPad(VOID);

/* Returns TRUE only when a Classic BR/EDR gamepad is connected (shares Classic ACL buffers with A2DP) */
BOOL BtHost_HasConnectedClassicBtPad(VOID);

/* Lookup human-readable device name from paired DB or scan cache (returns TRUE if found) */
BOOL BtHost_LookupDeviceName(const uint8_t bdAddr[6], char* outName, size_t outCap);

#ifdef __cplusplus
}
#endif

#endif /* BT360_HOST_H */
