/*
 * Realtek firmware download (see bt360_rtk_fw.h). Follows Linux drivers/bluetooth/btrtl.c:
 * rtlbt_parse_firmware (epatch v1), btrtl_setup_rtl8723b (config appended) and rtl_download_firmware (0xFC20).
 *
 * Runs inside BTstack's HCI init (HCI_INIT_CUSTOM_INIT), in the BT worker thread: one vendor command per
 * next_command() call, each answered by a Command Complete that BtRtk_OnHciEvent() sees first.
 * Whenever it downloads nothing it answers BTSTACK_CHIPSET_NO_INIT_SCRIPT, so HCI init goes on exactly as without a
 * chipset driver (hci.c only treats DONE after a script specially, for Broadcom: a delay and a reset).
 */
#include <xtl.h>
#include <string.h>
#include "krnl_usbd.h"
#include "bt360_log.h"
#include "bt360_rtk_fw.h"

#define RTK_MANUFACTURER        0x005Du
#define RTK_OPCODE_DOWNLOAD     0xFC20u
#define RTK_OPCODE_ROM_VERSION  0xFC6Du
#define HCI_OPCODE_LOCAL_VERSION 0x1001u
#define RTK_FRAG_LEN            252u
#define RTK_MAX_FW_BYTES        (64u * 1024u)
#define RTK_MAX_CFG_BYTES       (4u * 1024u)

/* Firmware files, as linux-firmware's rtl_bt/ folder ships them, next to the Blue360 app. */
#define RTK_FW_DIR "\\Device\\Harddisk0\\Partition1\\Apps\\Blue360\\rtl_bt\\"

/* Chips this driver patches: ROM identity (before any patch) -> firmware name, as btrtl.c's ic_id_table. */
typedef struct {
    uint16_t    lmp_subver;
    uint16_t    hci_rev;
    uint8_t     hci_ver;
    uint8_t     project_id;     /* the firmware's extension section must name this project */
    const char* name;           /* rtl_bt/<name>_fw.bin and rtl_bt/<name>_config.bin */
} RTK_CHIP;

static const RTK_CHIP g_rtkChips[] = {
    { 0x8761u, 0x000Bu, 0x0Au, 14u, "rtl8761bu" },  /* 8761BU: TP-Link UB600, ASUS USB-BT500, ... */
};

typedef enum {
    RTK_ST_START = 0,
    RTK_ST_W4_ROM_VERSION,
    RTK_ST_DOWNLOAD,
    RTK_ST_W4_LAST_FRAGMENT,
    RTK_ST_W4_NEW_VERSION,
    RTK_ST_DONE
} RTK_STATE;

static RTK_STATE      g_state;
static BOOL           g_versionValid;
static uint16_t       g_manufacturer, g_lmpSubver, g_hciRev;
static uint8_t        g_hciVer;
static BOOL           g_romValid;
static uint8_t        g_romVersion;
static uint8_t        g_lastStatus;
static const RTK_CHIP* g_chip;
static uint32_t       g_patchLen, g_sent, g_fragIndex, g_fragCount;

static uint8_t g_fileBuf[RTK_MAX_FW_BYTES];
static uint8_t g_patch[RTK_MAX_FW_BYTES + RTK_MAX_CFG_BYTES];

static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

/* Reads a whole file into buf; returns its length, 0 if missing or larger than max. */
static uint32_t rtk_read_file(const char* path, uint8_t* buf, uint32_t max) {
    ANSI_STRING       pathStr;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK   iosb;
    HANDLE            hFile = NULL;
    LARGE_INTEGER_K   off;
    NTSTATUS          st;

    RtlInitAnsiString(&pathStr, path);
    oa.RootDirectory = NULL;
    oa.ObjectName    = &pathStr;
    oa.Attributes    = OBJ_CASE_INSENSITIVE;
    memset(&iosb, 0, sizeof(iosb));
    st = NtCreateFile(&hFile, FILE_GENERIC_READ | SYNCHRONIZE, &oa, &iosb, NULL, FILE_ATTRIBUTE_NORMAL,
                      FILE_SHARE_READ, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
    if (!NT_SUCCESS(st) || hFile == NULL) {
        return 0u;
    }
    off.QuadPart = 0;
    memset(&iosb, 0, sizeof(iosb));
    st = NtReadFile(hFile, NULL, NULL, NULL, &iosb, buf, max, &off);
    NtClose(hFile);
    if (!NT_SUCCESS(st) || iosb.Information == 0u || iosb.Information >= max) {
        return 0u;   /* a file that fills the buffer may be cut off: refuse it */
    }
    return (uint32_t)iosb.Information;
}

/* epatch v1 ("Realtech"): the patch for chip_id = rom_version + 1, its last 4 bytes replaced by fw_version
   (btrtl.c rtlbt_parse_firmware). Returns the patch length in g_patch, 0 on a bad file. */
static uint32_t rtk_parse_epatch(const uint8_t* fw, uint32_t fwLen) {
    static const uint8_t extSig[4] = { 0x51u, 0x04u, 0xFDu, 0x77u };
    const uint8_t* p;
    int      projectId = -1;
    uint16_t numPatches, i;
    uint16_t patchLen = 0;
    uint32_t patchOff = 0;

    if (fwLen < 14u + 4u + 3u || memcmp(fw, "Realtech", 8) != 0) {
        BtLog_Printf("RTK FW: firma 'Realtech' ausente (solo epatch v1).");
        return 0u;
    }
    if (memcmp(fw + fwLen - 4u, extSig, 4) != 0) {
        BtLog_Printf("RTK FW: seccion de extension ausente.");
        return 0u;
    }
    /* Extension section, read backwards from its signature: (data, length, opcode) triples up to opcode 0xFF. */
    p = fw + fwLen - 4u;
    while (p >= fw + 14u + 3u) {
        uint8_t opcode = *--p;
        uint8_t length = *--p;
        uint8_t data   = *--p;
        if (opcode == 0xFFu) break;
        if (length == 0u || (uint32_t)(p - fw) < length) return 0u;   /* a bad length must not walk before the buffer */
        if (opcode == 0u && length == 1u) { projectId = data; break; }
        p -= length;
    }
    if (projectId != (int)g_chip->project_id) {
        BtLog_Printf("RTK FW: project id %d del archivo != %u del chip.", projectId, (unsigned)g_chip->project_id);
        return 0u;
    }

    numPatches = rd16(fw + 12);
    if (fwLen < 14u + 8u * (uint32_t)numPatches) return 0u;
    for (i = 0; i < numPatches; i++) {
        uint16_t chipId = rd16(fw + 14u + 2u * i);
        if (chipId == (uint16_t)(g_romVersion + 1u)) {
            patchLen = rd16(fw + 14u + 2u * numPatches + 2u * i);
            patchOff = rd32(fw + 14u + 4u * numPatches + 4u * i);
            break;
        }
    }
    if (patchOff == 0u || patchLen < 4u || patchOff > fwLen || patchLen > fwLen - patchOff) {
        BtLog_Printf("RTK FW: no hay parche para rom_version %u.", (unsigned)g_romVersion);
        return 0u;
    }
    memcpy(g_patch, fw + patchOff, patchLen - 4u);
    memcpy(g_patch + patchLen - 4u, fw + 8, 4);   /* fw_version */
    return patchLen;
}

static BOOL rtk_prepare_patch(void) {
    char     path[128];
    uint32_t fwLen, cfgLen;

    RtlSnprintf(path, sizeof(path), "%s%s_fw.bin", RTK_FW_DIR, g_chip->name);
    fwLen = rtk_read_file(path, g_fileBuf, sizeof(g_fileBuf));
    if (fwLen == 0u) {
        BtLog_Printf("RTK FW: %s no encontrado -> sigue con el firmware ROM.", path);
        return FALSE;
    }
    g_patchLen = rtk_parse_epatch(g_fileBuf, fwLen);
    if (g_patchLen == 0u) return FALSE;

    /* The config, appended to the patch (btrtl_setup_rtl8723b); optional for these chips. */
    RtlSnprintf(path, sizeof(path), "%s%s_config.bin", RTK_FW_DIR, g_chip->name);
    cfgLen = rtk_read_file(path, g_patch + g_patchLen, RTK_MAX_CFG_BYTES);
    g_patchLen += cfgLen;

    g_sent      = 0u;
    g_fragIndex = 0u;
    g_fragCount = g_patchLen / RTK_FRAG_LEN + 1u;
    BtLog_Printf("RTK FW: %s rom_version=%u -> parche %lu B + config %lu B en %lu fragmentos.",
                 g_chip->name, (unsigned)g_romVersion, (unsigned long)(g_patchLen - cfgLen),
                 (unsigned long)cfgLen, (unsigned long)g_fragCount);
    return TRUE;
}

/* One 0xFC20 fragment into buf (opcode, length, index, data), as rtl_download_firmware. */
static void rtk_build_fragment(uint8_t* buf) {
    uint32_t i   = g_fragIndex;
    uint32_t len = RTK_FRAG_LEN;
    uint8_t  index = (uint8_t)(i <= 0x7Fu ? i : ((i - 0x80u) % 0x7Fu) + 1u);

    if (i == g_fragCount - 1u) {
        index |= 0x80u;   /* data end */
        len = g_patchLen % RTK_FRAG_LEN;
    }
    buf[0] = (uint8_t)(RTK_OPCODE_DOWNLOAD & 0xFFu);
    buf[1] = (uint8_t)(RTK_OPCODE_DOWNLOAD >> 8);
    buf[2] = (uint8_t)(len + 1u);
    buf[3] = index;
    memcpy(buf + 4, g_patch + g_sent, len);
    g_sent += RTK_FRAG_LEN;
    g_fragIndex++;
}

static void rtk_build_simple(uint8_t* buf, uint16_t opcode) {
    buf[0] = (uint8_t)(opcode & 0xFFu);
    buf[1] = (uint8_t)(opcode >> 8);
    buf[2] = 0u;
}

static void chipset_init(const void* config) {
    (void)config;
    g_state      = RTK_ST_START;
    g_romValid   = FALSE;
    g_chip       = NULL;
    g_lastStatus = 0u;
}

static btstack_chipset_result_t chipset_next_command(uint8_t* buf) {
    uint32_t i;

    switch (g_state) {
    case RTK_ST_START:
        g_state = RTK_ST_DONE;
        if (!g_versionValid || g_manufacturer != RTK_MANUFACTURER) {
            return BTSTACK_CHIPSET_NO_INIT_SCRIPT;
        }
        for (i = 0; i < sizeof(g_rtkChips) / sizeof(g_rtkChips[0]); i++) {
            if (g_rtkChips[i].lmp_subver == g_lmpSubver && g_rtkChips[i].hci_rev == g_hciRev &&
                g_rtkChips[i].hci_ver == g_hciVer) {
                g_chip = &g_rtkChips[i];
            }
        }
        if (g_chip == NULL) {
            /* Another Realtek chip, or one whose firmware is already patched (lmp_subver changes then). */
            BtLog_Printf("RTK FW: chip lmp_subver=0x%04X hci_rev=0x%04X sin descarga.", (unsigned)g_lmpSubver,
                         (unsigned)g_hciRev);
            return BTSTACK_CHIPSET_NO_INIT_SCRIPT;
        }
        rtk_build_simple(buf, RTK_OPCODE_ROM_VERSION);
        g_state = RTK_ST_W4_ROM_VERSION;
        return BTSTACK_CHIPSET_VALID_COMMAND;

    case RTK_ST_W4_ROM_VERSION:
        g_state = RTK_ST_DONE;
        if (!g_romValid) {
            BtLog_Printf("RTK FW: sin rom_version -> sigue con el firmware ROM.");
            return BTSTACK_CHIPSET_NO_INIT_SCRIPT;
        }
        if (!rtk_prepare_patch()) {
            return BTSTACK_CHIPSET_NO_INIT_SCRIPT;
        }
        g_lastStatus = 0u;
        g_state = RTK_ST_DOWNLOAD;
        /* fall through */

    case RTK_ST_DOWNLOAD:
        if (g_lastStatus != 0u) {
            BtLog_Printf("RTK FW: fragmento %lu rechazado (status=0x%02X) -> descarga abortada.",
                         (unsigned long)g_fragIndex, (unsigned)g_lastStatus);
            g_state = RTK_ST_DONE;
            return BTSTACK_CHIPSET_NO_INIT_SCRIPT;
        }
        rtk_build_fragment(buf);
        if (g_fragIndex == g_fragCount) {
            g_state = RTK_ST_W4_LAST_FRAGMENT;
        }
        return BTSTACK_CHIPSET_VALID_COMMAND;

    case RTK_ST_W4_LAST_FRAGMENT:
        if (g_lastStatus != 0u) {
            BtLog_Printf("RTK FW: ultimo fragmento rechazado (status=0x%02X).", (unsigned)g_lastStatus);
            g_state = RTK_ST_DONE;
            return BTSTACK_CHIPSET_NO_INIT_SCRIPT;
        }
        BtLog_Printf("RTK FW: descarga completa (%lu fragmentos) -> leyendo la version nueva.",
                     (unsigned long)g_fragCount);
        g_versionValid = FALSE;
        rtk_build_simple(buf, HCI_OPCODE_LOCAL_VERSION);
        g_state = RTK_ST_W4_NEW_VERSION;
        return BTSTACK_CHIPSET_VALID_COMMAND;

    case RTK_ST_W4_NEW_VERSION:
        g_state = RTK_ST_DONE;
        BtLog_Printf("RTK FW: firmware activo, lmp_subver=0x%04X hci_rev=0x%04X.", (unsigned)g_lmpSubver,
                     (unsigned)g_hciRev);
        return BTSTACK_CHIPSET_DONE;

    default:
        return BTSTACK_CHIPSET_NO_INIT_SCRIPT;
    }
}

static const btstack_chipset_t g_rtkChipset = {
    "Realtek-BT360",
    chipset_init,
    chipset_next_command,
    NULL,   /* no UART: no baud rate */
    NULL    /* keeps the controller's own BD_ADDR */
};

const btstack_chipset_t* BtRtk_GetChipset(void) {
    return &g_rtkChipset;
}

void BtRtk_OnHciEvent(const uint8_t* packet, uint32_t len) {
    uint16_t opcode;
    if (len < 6u || packet[0] != 0x0Eu) {
        return;   /* Command Complete only */
    }
    opcode = rd16(packet + 3);
    if (opcode == HCI_OPCODE_LOCAL_VERSION && len >= 14u && packet[5] == 0u) {
        g_hciVer       = packet[6];
        g_hciRev       = rd16(packet + 7);
        g_manufacturer = rd16(packet + 10);
        g_lmpSubver    = rd16(packet + 12);
        g_versionValid = TRUE;
    } else if (opcode == RTK_OPCODE_ROM_VERSION) {
        g_romValid   = (packet[5] == 0u && len >= 7u);
        g_romVersion = g_romValid ? packet[6] : 0u;
    } else if (opcode == RTK_OPCODE_DOWNLOAD) {
        g_lastStatus = packet[5];
    }
}
