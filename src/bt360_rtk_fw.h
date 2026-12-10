/*
 * Realtek firmware download for USB dongles whose ROM firmware does not work on its own
 * (e.g. TP-Link UB600, 37AD:0600: an RTL8761BU that comes up but finds no device until patched).
 *
 * A BTstack chipset driver (hci_set_chipset): during HCI init, after Read Local Version, it reads the Realtek ROM
 * version (vendor 0xFC6D), takes the matching patch from rtl_bt/<chip>_fw.bin (Linux linux-firmware layout, epatch
 * v1 "Realtech"), appends rtl_bt/<chip>_config.bin and downloads both with vendor 0xFC20, as Linux btrtl.c does.
 * Without the firmware files, or on any other controller, it does nothing.
 */
#ifndef BT360_RTK_FW_H
#define BT360_RTK_FW_H

#include <stdint.h>
#include "btstack_chipset.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The chipset driver to pass to hci_set_chipset() after hci_init(). */
const btstack_chipset_t* BtRtk_GetChipset(void);

/* Every HCI event from the controller, before BTstack sees it (hci_transport_xb360.c). */
void BtRtk_OnHciEvent(const uint8_t* packet, uint32_t len);

#ifdef __cplusplus
}
#endif

#endif /* BT360_RTK_FW_H */
