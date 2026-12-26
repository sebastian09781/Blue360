#ifndef BT360_XINPUT_H
#define BT360_XINPUT_H

#include <xtl.h>
#include <stdint.h>
#include "bt360_ipc.h"

#define BT360_MAX_VIRTUAL_PADS 4u

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize XAM/XInputd virtual controller hooks & XNotify (call at PASSIVE_LEVEL) */
BOOL BtXInput_Init(VOID);
VOID BtXInput_InstallGuards(VOID); /* H1/H2: protect XInputd exports from the virtual context (worker, 60 s after boot) */

/* Allocate/release a virtual XInput controller bound cleanly to a free XAM user slot (0..3) */
int  BtXInput_AttachSlot(uint8_t* outUserIndex);
VOID BtXInput_DetachSlot(int slot);
BOOL BtXInput_AnyXamBound(VOID); /* DPC-safe: any virtual slot bound in XAM (Silent-Park included) */
ULONG BtXInput_VirtualReadCount(VOID); /* H1 trace: how many times XAM read a virtual pad */

/* Associate device metadata (BD_ADDR or USB VID:PID, type, name) & live battery info for remap & IPC */
VOID BtXInput_SetSlotMeta(int slot, const uint8_t deviceId[6], BOOL isUsb, uint8_t padType, const char* name);
VOID BtXInput_SetSlotBattery(int slot, uint8_t batteryInfo);

/* Update latest gamepad state + guide button press from BTstack HID/BLE or USB HID report */
VOID BtXInput_UpdateState(int slot, const XINPUT_GAMEPAD* gamepad, BOOL guidePressed);

/* Hold/release the Consumer-page Home/Back/Menu keys (BT_CKEY_* from BtHid_ParseConsumerKeys) */
VOID BtXInput_SetConsumerKeys(int slot, uint8_t keys);

/* Poll pending rumble (returns TRUE if changed since last read) */
BOOL BtXInput_ConsumeRumble(int slot, uint8_t* outLeft, uint8_t* outRight);

/* IPC helpers: active virtual ports, raw/mapped state snapshot, and timed TestRumble */
VOID BtXInput_GetActivePorts(BT360_IPC_PORT_INFO outPorts[4]);
BOOL BtXInput_GetRawPortState(DWORD userIndex, XINPUT_GAMEPAD* outRaw, XINPUT_GAMEPAD* outMapped);

/* Raw HID capture for "Send my controller": callers pass every input report (after the BT 0xA1 header) */
VOID BtXInput_CaptureReport(int slot, const uint8_t* report, uint16_t len, const uint8_t* desc, uint16_t descLen);
BOOL BtXInput_GetRawCapture(DWORD userIndex, BT360_IPC_RAW_CAPTURE* out);
BOOL BtXInput_TriggerTestRumble(DWORD userIndex, uint8_t left, uint8_t right, DWORD durationMs);
VOID BtXInput_TickTestRumble(VOID);
VOID BtXInput_TickPower(VOID); /* worker: low battery notice and 15 min idle power-off */

/* Native Xbox 360 toast notification via XNotifyQueueUI (xam ord 656) */
VOID BtXInput_Notify(const WCHAR* message);
VOID BtXInput_NotifyAscii(const char* ascii);

/* Check if LB + RB + BACK is held for >= 2000 ms while Xbox Guide is open (0% in-game leak!) */
BOOL BtXInput_PollQuickScanCombo(VOID);

/* Guide-open-only audio volume control (XamIsUIActive ord 748, 0% game interference!):
 * Open Xbox Guide -> Right Stick Up (+5%), Right Stick Down (-5%), Right Stick Click (Mute, on release).
 * Returns: 0 = none, 1 = Vol Up, -1 = Vol Down, 2 = Toggle Mute */
int  BtXInput_PollAudioHotkey(VOID);

/* Guide-open-only music control: Right Stick Right / Left (next / previous), RS Click tap (play/pause),
 * LT / RT held + Right Stick Up / Down (game / music volume).
 * Call after BtXInput_PollAudioHotkey. Returns 0 or a BT360_MUSIC_* command. */
DWORD BtXInput_PollMusicHotkey(VOID);

#ifdef __cplusplus
}
#endif

#endif /* BT360_XINPUT_H */
