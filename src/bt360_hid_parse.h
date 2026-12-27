#ifndef BT360_HID_PARSE_H
#define BT360_HID_PARSE_H

#include <xtl.h>
#include <stdint.h>

typedef enum _BT360_PAD_TYPE {
    BT_PAD_UNKNOWN = 0,
    BT_PAD_GENERIC_HID,
    BT_PAD_DS4,
    BT_PAD_DUALSENSE,
    BT_PAD_SWITCH_PRO,
    BT_PAD_DS3,
    BT_PAD_XBOX_BLE
} BT360_PAD_TYPE;

#ifdef __cplusplus
extern "C" {
#endif

/* Identify controller family from Bluetooth device name or USB/BT VID:PID */
BT360_PAD_TYPE BtHid_DetectPadType(const char* name, uint16_t vid, uint16_t pid, BOOL isBle);
const char*    BtHid_PadTypeName(BT360_PAD_TYPE type);

const uint8_t* BtHid_KnownDescriptor(const char* name, uint16_t* len);

/* Parse incoming Classic or BLE HID report into native XINPUT_GAMEPAD + Guide flag */
BOOL BtHid_ParseReport(
    BT360_PAD_TYPE  padType,
    const uint8_t*  report,
    uint16_t        reportLen,
    const uint8_t*  hidDescriptor,
    uint16_t        hidDescriptorLen,
    XINPUT_GAMEPAD* outGamepad,
    BOOL*           outGuide
);

/* Same for wired USB pads: knows the PC / Switch button order of some VID:PIDs (see g_pcPads) */
BOOL BtHid_ParseUsbReport(BT360_PAD_TYPE padType, uint16_t vid, uint16_t pid, const uint8_t* report, uint16_t reportLen,
                          const uint8_t* hidDescriptor, uint16_t hidDescriptorLen, XINPUT_GAMEPAD* outGamepad, BOOL* outGuide);

/* Android-mode pads (GameSir, Ipega...) send Home/Back/Menu as Consumer-page keys (0x0C: 0x223/0x224/0x40),
 * usually in their own report ID. Returns the BT_CKEY_* bits held in this report, or BT_CKEY_ABSENT if the
 * report carries none of those keys (then the caller keeps the previous state). Also the Guide of old Xbox firmware (Desktop page, 0x85).
 * Generic HID and Xbox pads only. */
#define BT_CKEY_HOME    0x01u
#define BT_CKEY_BACK    0x02u
#define BT_CKEY_MENU    0x04u
#define BT_CKEY_ABSENT  0xFFu
uint8_t BtHid_ParseConsumerKeys(const uint8_t* report, uint16_t reportLen,
                                const uint8_t* hidDescriptor, uint16_t hidDescriptorLen);

/* Extract controller battery percentage + charging bit from Classic HID reports (BT360_BATT_UNKNOWN if N/A) */
uint8_t BtHid_ExtractBattery(BT360_PAD_TYPE padType, const uint8_t* report, uint16_t reportLen);

/* Battery byte (BT360_BATT_*) -> the 0..3 level of an original pad, or -1 if unknown */
int BtHid_BatteryLevel(uint8_t batteryInfo);

/* TRUE while the player presses something: buttons, triggers or a stick well past its center noise */
BOOL BtHid_PadInUse(const XINPUT_GAMEPAD* gp, BOOL guide);

/* Build rumble/LED output reports (returns payload length, or 0 if unsupported) */
uint16_t BtHid_BuildDs4Rumble(uint8_t* outBuf, uint16_t cap, uint8_t playerIndex, uint8_t left, uint8_t right);
uint16_t BtHid_BuildDs4UsbRumble(uint8_t* outBuf, uint16_t cap, uint8_t left, uint8_t right);
uint16_t BtHid_BuildDualSenseRumble(uint8_t* outBuf, uint16_t cap, uint8_t playerIndex, uint8_t left, uint8_t right);
uint16_t BtHid_BuildDualSenseUsbRumble(uint8_t* outBuf, uint16_t cap, uint8_t left, uint8_t right);
uint16_t BtHid_BuildDs3LedRumble(uint8_t* outBuf, uint16_t cap, uint8_t playerIndex, uint8_t left, uint8_t right);
uint16_t BtHid_BuildXboxBleRumble(uint8_t* outBuf, uint16_t cap, uint8_t left, uint8_t right);

/* Build Switch Pro init subcommands (0x03 0x30 full report mode, 0x30 player LED) */
uint16_t BtHid_BuildSwitchProSubcmd(uint8_t* outBuf, uint16_t cap, uint8_t packetCounter,
                                    uint8_t subcmd, const uint8_t* arg, uint8_t argLen);
uint16_t BtHid_BuildSwitchProRumble(uint8_t* outBuf, uint16_t cap, uint8_t packetCounter,
                                    uint8_t left, uint8_t right);

#ifdef __cplusplus
}
#endif

#endif /* BT360_HID_PARSE_H */
