#include "bt360_hid_parse.h"
#include "btstack_hid_parser.h"
#include <string.h>

static int str_contains_ci(const char* haystack, const char* needle) {
    size_t i, j;
    if (!haystack || !needle || !*needle) {
        return 0;
    }
    for (i = 0; haystack[i]; i++) {
        for (j = 0; needle[j]; j++) {
            char a = haystack[i + j];
            char b = needle[j];
            if (!a) return 0;
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
        }
        if (!needle[j]) return 1;
    }
    return 0;
}

/* Captured on the Xbox with these controllers in Android mode. */
static const uint8_t gamesir_t4_descriptor[] = {
    0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x02, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08,
    0x09, 0xCD, 0x09, 0xB6, 0x09, 0xB5, 0x09, 0xEA, 0x09, 0xE9, 0x09, 0xB8, 0x0A, 0x24, 0x02, 0x0A,
    0x23, 0x02, 0x81, 0x02, 0xC0, 0x05, 0x01, 0x09, 0x05, 0xA1, 0x01, 0x85, 0x07, 0x09, 0x01, 0xA1,
    0x00, 0x09, 0x30, 0x09, 0x31, 0x09, 0x32, 0x09, 0x35, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08,
    0x95, 0x04, 0x81, 0x02, 0xC0, 0x09, 0x39, 0x15, 0x00, 0x25, 0x07, 0x35, 0x00, 0x46, 0x3B, 0x01,
    0x65, 0x14, 0x75, 0x04, 0x95, 0x01, 0x81, 0x42, 0x75, 0x04, 0x95, 0x01, 0x81, 0x01, 0x05, 0x09,
    0x19, 0x01, 0x29, 0x10, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x10, 0x81, 0x02, 0x05, 0x02,
    0x15, 0x00, 0x26, 0xFF, 0x00, 0x09, 0xC4, 0x09, 0xC5, 0x95, 0x02, 0x75, 0x08, 0x81, 0x02, 0x75,
    0x08, 0x95, 0x01, 0x81, 0x01, 0xC0,
};
static const uint8_t gamesir_nova_descriptor[] = {
    0x05, 0x01, 0x09, 0x05, 0xA1, 0x01, 0x85, 0x01, 0x05, 0x01, 0x09, 0x01, 0xA1, 0x00, 0x09, 0x30,
    0x09, 0x31, 0x09, 0x32, 0x09, 0x35, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x04, 0x81,
    0x02, 0xC0, 0x09, 0x39, 0x15, 0x00, 0x25, 0x07, 0x35, 0x00, 0x46, 0x3B, 0x01, 0x65, 0x14, 0x75,
    0x04, 0x95, 0x01, 0x81, 0x42, 0x75, 0x04, 0x95, 0x01, 0x81, 0x01, 0x05, 0x09, 0x19, 0x01, 0x29,
    0x10, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x10, 0x81, 0x02, 0x05, 0x02, 0x15, 0x00, 0x26,
    0xFF, 0x00, 0x09, 0xC4, 0x09, 0xC5, 0x95, 0x02, 0x75, 0x08, 0x81, 0x02, 0x05, 0x0C, 0x09, 0x30,
    0x09, 0xE9, 0x09, 0xEA, 0x75, 0x01, 0x95, 0x03, 0x81, 0x02, 0x95, 0x05, 0x81, 0x03, 0xC0, 0x05,
    0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x03, 0x09, 0x40, 0x0A, 0x23, 0x02, 0x0A, 0x24, 0x02, 0x09,
    0x65, 0x05, 0x07, 0x09, 0x46, 0x05, 0x0C, 0x09, 0x8F, 0x09, 0xEA, 0x09, 0xE9, 0x75, 0x01, 0x95,
    0x08, 0x81, 0x02, 0x95, 0x08, 0x81, 0x03, 0xC0,
};

const uint8_t* BtHid_KnownDescriptor(const char* name, uint16_t* len) {
    *len = 0;
    if (str_contains_ci(name, "gamesir-t4pro")) {
        *len = sizeof(gamesir_t4_descriptor);
        return gamesir_t4_descriptor;
    }
    if (str_contains_ci(name, "gamesir-nova lite")) {
        *len = sizeof(gamesir_nova_descriptor);
        return gamesir_nova_descriptor;
    }
    return NULL;
}

static SHORT u8_to_s16_axis(uint8_t v, BOOL invert) {
    int32_t s = ((int32_t)v - 128) * 256;
    if (invert) s = -s;
    if (s > 32767)  s = 32767;
    if (s < -32768) s = -32768;
    return (SHORT)s;
}

static SHORT u16_to_s16_axis(uint16_t v, BOOL invert) {
    int32_t s = (int32_t)v - 32768;
    if (invert) s = -s;
    if (s > 32767)  s = 32767;
    if (s < -32768) s = -32768;
    return (SHORT)s;
}

/* Smooth rescaled anti-drift deadzone (zeroes minor resting offset without losing precision) */
static SHORT apply_stick_deadzone(SHORT v, int32_t dz) {
    int32_t x = (int32_t)v;
    if (x > -dz && x < dz) {
        return 0;
    }
    if (x > 0) {
        x = ((x - dz) * 32767) / (32767 - dz);
        if (x > 32767) x = 32767;
    } else {
        x = ((x + dz) * 32767) / (32767 - dz);
        if (x < -32768) x = -32768;
    }
    return (SHORT)x;
}

static SHORT switch_12bit_to_s16(uint16_t raw, BOOL invert) {
    int32_t s;
    if (raw < 600u)  raw = 600u;
    if (raw > 3500u) raw = 3500u;
    s = ((int32_t)raw - 2048) * 32767 / 1450;
    if (invert) s = -s;
    if (s > 32767)  s = 32767;
    if (s < -32768) s = -32768;
    return (SHORT)s;
}

static WORD hat_0to7_to_dpad(uint8_t hat) {
    switch (hat & 0x0Fu) {
        case 0: return XINPUT_GAMEPAD_DPAD_UP;
        case 1: return (WORD)(XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_RIGHT);
        case 2: return XINPUT_GAMEPAD_DPAD_RIGHT;
        case 3: return (WORD)(XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_RIGHT);
        case 4: return XINPUT_GAMEPAD_DPAD_DOWN;
        case 5: return (WORD)(XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT);
        case 6: return XINPUT_GAMEPAD_DPAD_LEFT;
        case 7: return (WORD)(XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_LEFT);
        default: return 0;
    }
}

static uint32_t bt_crc32_seed(uint8_t seed, const uint8_t* data, uint16_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    uint16_t i;
    int      b;
    /* Process seed byte (0xA2 for HID Output Report over BT) */
    crc ^= (uint32_t)seed;
    for (b = 0; b < 8; b++) {
        crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
    }
    for (i = 0; i < len; i++) {
        crc ^= (uint32_t)data[i];
        for (b = 0; b < 8; b++) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

BT360_PAD_TYPE BtHid_DetectPadType(const char* name, uint16_t vid, uint16_t pid, BOOL isBle) {
    if (vid == 0x054Cu) {
        if (pid == 0x0CE6u || pid == 0x0DF2u)                   return BT_PAD_DUALSENSE;
        if (pid == 0x05C4u || pid == 0x09CCu || pid == 0x0BA0u) return BT_PAD_DS4;
        if (pid == 0x0268u)                                     return BT_PAD_DS3;
    }
    if (vid == 0x057Eu && (pid == 0x2009u || pid == 0x2006u || pid == 0x2007u)) {
        return BT_PAD_SWITCH_PRO;
    }
    if (vid == 0x045Eu) {
        return BT_PAD_XBOX_BLE;
    }

    if (name != NULL) {
        if (str_contains_ci(name, "Xbox"))                  return BT_PAD_XBOX_BLE;
        if (str_contains_ci(name, "DualSense"))             return BT_PAD_DUALSENSE;
        if (str_contains_ci(name, "Wireless Controller"))   return isBle ? BT_PAD_XBOX_BLE : BT_PAD_DS4;
        if (str_contains_ci(name, "Pro Controller"))        return BT_PAD_SWITCH_PRO;
        if (str_contains_ci(name, "PLAYSTATION(R)3"))       return BT_PAD_DS3;
    }

    /* Unnamed BLE pad: keep the old Xbox assumption. A named non-Xbox BLE pad (e.g. "kLPB5000Qi")
     * has its own report layout, so it goes through the descriptor-driven generic parser. */
    if (isBle && (name == NULL || name[0] == '\0')) {
        return BT_PAD_XBOX_BLE;
    }
    return BT_PAD_GENERIC_HID;
}

const char* BtHid_PadTypeName(BT360_PAD_TYPE type) {
    switch (type) {
        case BT_PAD_DS4:         return "DualShock 4";
        case BT_PAD_DUALSENSE:   return "DualSense";
        case BT_PAD_SWITCH_PRO:  return "Switch Pro";
        case BT_PAD_DS3:         return "DualShock 3";
        case BT_PAD_XBOX_BLE:    return "Xbox BT (BLE)";
        case BT_PAD_GENERIC_HID: return "Generic HID";
        default:                 return "Unknown";
    }
}

/* --- DualShock 4 (Report 0x11 full 78-byte or Report 0x01 basic 10-byte) --- */
static BOOL parse_ds4(const uint8_t* r, uint16_t len, XINPUT_GAMEPAD* gp, BOOL* guide) {
    const uint8_t* p;
    uint8_t b0, b1, b2;

    if (len >= 12u && r[0] == 0x11u) {
        p = &r[3]; /* 0x11, flags1, flags2, LX, LY, RX, RY, btn0, btn1, btn2, LT, RT */
    } else if (len >= 10u && r[0] == 0x01u) {
        p = &r[1];
    } else {
        return FALSE;
    }

    gp->sThumbLX = u8_to_s16_axis(p[0], FALSE);
    gp->sThumbLY = u8_to_s16_axis(p[1], TRUE);
    gp->sThumbRX = u8_to_s16_axis(p[2], FALSE);
    gp->sThumbRY = u8_to_s16_axis(p[3], TRUE);

    b0 = p[4];
    b1 = p[5];
    b2 = p[6];

    gp->wButtons |= hat_0to7_to_dpad(b0 & 0x0Fu);
    if (b0 & 0x10u) gp->wButtons |= XINPUT_GAMEPAD_X; /* Square */
    if (b0 & 0x20u) gp->wButtons |= XINPUT_GAMEPAD_A; /* Cross  */
    if (b0 & 0x40u) gp->wButtons |= XINPUT_GAMEPAD_B; /* Circle */
    if (b0 & 0x80u) gp->wButtons |= XINPUT_GAMEPAD_Y; /* Triangle */

    if (b1 & 0x01u) gp->wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
    if (b1 & 0x02u) gp->wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
    if (b1 & 0x10u) gp->wButtons |= XINPUT_GAMEPAD_BACK;  /* Share */
    if (b1 & 0x20u) gp->wButtons |= XINPUT_GAMEPAD_START; /* Options */
    if (b1 & 0x40u) gp->wButtons |= XINPUT_GAMEPAD_LEFT_THUMB;
    if (b1 & 0x80u) gp->wButtons |= XINPUT_GAMEPAD_RIGHT_THUMB;

    *guide = ((b2 & 0x01u) != 0) ? TRUE : FALSE;

    gp->bLeftTrigger  = p[7];
    gp->bRightTrigger = p[8];
    if (gp->bLeftTrigger == 0 && (b1 & 0x04u))  gp->bLeftTrigger  = 255u;
    if (gp->bRightTrigger == 0 && (b1 & 0x08u)) gp->bRightTrigger = 255u;
    return TRUE;
}

/* --- DualSense (Report 0x31 full 78-byte after Feature 0x05, or basic Report 0x01) --- */
static BOOL parse_dualsense(const uint8_t* r, uint16_t len, XINPUT_GAMEPAD* gp, BOOL* guide) {
    if (len >= 12u && r[0] == 0x31u) {
        /* 0x31, seq, LX, LY, RX, RY, LT, RT, cnt, btn0, btn1, btn2 */
        uint8_t b0 = r[9];
        uint8_t b1 = r[10];
        uint8_t b2 = r[11];

        gp->sThumbLX      = u8_to_s16_axis(r[2], FALSE);
        gp->sThumbLY      = u8_to_s16_axis(r[3], TRUE);
        gp->sThumbRX      = u8_to_s16_axis(r[4], FALSE);
        gp->sThumbRY      = u8_to_s16_axis(r[5], TRUE);
        gp->bLeftTrigger  = r[6];
        gp->bRightTrigger = r[7];

        gp->wButtons |= hat_0to7_to_dpad(b0 & 0x0Fu);
        if (b0 & 0x10u) gp->wButtons |= XINPUT_GAMEPAD_X;
        if (b0 & 0x20u) gp->wButtons |= XINPUT_GAMEPAD_A;
        if (b0 & 0x40u) gp->wButtons |= XINPUT_GAMEPAD_B;
        if (b0 & 0x80u) gp->wButtons |= XINPUT_GAMEPAD_Y;

        if (b1 & 0x01u) gp->wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
        if (b1 & 0x02u) gp->wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
        if (b1 & 0x10u) gp->wButtons |= XINPUT_GAMEPAD_BACK;
        if (b1 & 0x20u) gp->wButtons |= XINPUT_GAMEPAD_START;
        if (b1 & 0x40u) gp->wButtons |= XINPUT_GAMEPAD_LEFT_THUMB;
        if (b1 & 0x80u) gp->wButtons |= XINPUT_GAMEPAD_RIGHT_THUMB;

        *guide = ((b2 & 0x01u) != 0) ? TRUE : FALSE;
        return TRUE;
    }
    if (len >= 11u && r[0] == 0x01u) {
        /* USB DualSense Input Report 0x01: LX, LY, RX, RY, LT, RT, seq, btn0, btn1, btn2 */
        uint8_t b0 = r[8];
        uint8_t b1 = r[9];
        uint8_t b2 = r[10];

        gp->sThumbLX      = u8_to_s16_axis(r[1], FALSE);
        gp->sThumbLY      = u8_to_s16_axis(r[2], TRUE);
        gp->sThumbRX      = u8_to_s16_axis(r[3], FALSE);
        gp->sThumbRY      = u8_to_s16_axis(r[4], TRUE);
        gp->bLeftTrigger  = r[5];
        gp->bRightTrigger = r[6];

        gp->wButtons |= hat_0to7_to_dpad(b0 & 0x0Fu);
        if (b0 & 0x10u) gp->wButtons |= XINPUT_GAMEPAD_X;
        if (b0 & 0x20u) gp->wButtons |= XINPUT_GAMEPAD_A;
        if (b0 & 0x40u) gp->wButtons |= XINPUT_GAMEPAD_B;
        if (b0 & 0x80u) gp->wButtons |= XINPUT_GAMEPAD_Y;

        if (b1 & 0x01u) gp->wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
        if (b1 & 0x02u) gp->wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
        if (b1 & 0x10u) gp->wButtons |= XINPUT_GAMEPAD_BACK;
        if (b1 & 0x20u) gp->wButtons |= XINPUT_GAMEPAD_START;
        if (b1 & 0x40u) gp->wButtons |= XINPUT_GAMEPAD_LEFT_THUMB;
        if (b1 & 0x80u) gp->wButtons |= XINPUT_GAMEPAD_RIGHT_THUMB;

        *guide = ((b2 & 0x01u) != 0) ? TRUE : FALSE;
        return TRUE;
    }
    return FALSE;
}

/* --- Switch Pro Controller (Report 0x30 full 60Hz after subcmd 0x03 0x30, or 0x3F fallback) --- */
static BOOL parse_switch_pro(const uint8_t* r, uint16_t len, XINPUT_GAMEPAD* gp, BOOL* guide) {
    if (len >= 12u && r[0] == 0x30u) {
        uint8_t br = r[3]; /* Y=01, X=02, B=04, A=08, R=40, ZR=80 */
        uint8_t bm = r[4]; /* -=01, +=02, RS=04, LS=08, Home=10 */
        uint8_t bl = r[5]; /* Down=01, Up=02, Right=04, Left=08, L=40, ZL=80 */
        uint16_t lx = (uint16_t)(r[6] | ((uint16_t)(r[7] & 0x0Fu) << 8));
        uint16_t ly = (uint16_t)((r[7] >> 4) | ((uint16_t)r[8] << 4));
        uint16_t rx = (uint16_t)(r[9] | ((uint16_t)(r[10] & 0x0Fu) << 8));
        uint16_t ry = (uint16_t)((r[10] >> 4) | ((uint16_t)r[11] << 4));

        /* Positional Xbox layout (bottom=A, right=B, left=X, top=Y) */
        if (br & 0x04u) gp->wButtons |= XINPUT_GAMEPAD_A; /* Switch B */
        if (br & 0x08u) gp->wButtons |= XINPUT_GAMEPAD_B; /* Switch A */
        if (br & 0x01u) gp->wButtons |= XINPUT_GAMEPAD_X; /* Switch Y */
        if (br & 0x02u) gp->wButtons |= XINPUT_GAMEPAD_Y; /* Switch X */
        if (br & 0x40u) gp->wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
        if (br & 0x80u) gp->bRightTrigger = 255u;

        if (bm & 0x01u) gp->wButtons |= XINPUT_GAMEPAD_BACK;
        if (bm & 0x02u) gp->wButtons |= XINPUT_GAMEPAD_START;
        if (bm & 0x04u) gp->wButtons |= XINPUT_GAMEPAD_RIGHT_THUMB;
        if (bm & 0x08u) gp->wButtons |= XINPUT_GAMEPAD_LEFT_THUMB;
        *guide = ((bm & 0x10u) != 0) ? TRUE : FALSE;

        if (bl & 0x01u) gp->wButtons |= XINPUT_GAMEPAD_DPAD_DOWN;
        if (bl & 0x02u) gp->wButtons |= XINPUT_GAMEPAD_DPAD_UP;
        if (bl & 0x04u) gp->wButtons |= XINPUT_GAMEPAD_DPAD_RIGHT;
        if (bl & 0x08u) gp->wButtons |= XINPUT_GAMEPAD_DPAD_LEFT;
        if (bl & 0x40u) gp->wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
        if (bl & 0x80u) gp->bLeftTrigger = 255u;

        gp->sThumbLX = switch_12bit_to_s16(lx, FALSE);
        gp->sThumbLY = switch_12bit_to_s16(ly, FALSE); /* Switch Y+ is already up */
        gp->sThumbRX = switch_12bit_to_s16(rx, FALSE);
        gp->sThumbRY = switch_12bit_to_s16(ry, FALSE);
        return TRUE;
    }
    return FALSE;
}

/* --- DualShock 3 (49-byte Report 0x01) --- */
static BOOL parse_ds3(const uint8_t* r, uint16_t len, XINPUT_GAMEPAD* gp, BOOL* guide) {
    uint8_t b0, b1, b2;
    if (len < 20u || r[0] != 0x01u) {
        return FALSE;
    }
    b0 = r[2];
    b1 = r[3];
    b2 = r[4];

    if (b0 & 0x01u) gp->wButtons |= XINPUT_GAMEPAD_BACK;
    if (b0 & 0x02u) gp->wButtons |= XINPUT_GAMEPAD_LEFT_THUMB;
    if (b0 & 0x04u) gp->wButtons |= XINPUT_GAMEPAD_RIGHT_THUMB;
    if (b0 & 0x08u) gp->wButtons |= XINPUT_GAMEPAD_START;
    if (b0 & 0x10u) gp->wButtons |= XINPUT_GAMEPAD_DPAD_UP;
    if (b0 & 0x20u) gp->wButtons |= XINPUT_GAMEPAD_DPAD_RIGHT;
    if (b0 & 0x40u) gp->wButtons |= XINPUT_GAMEPAD_DPAD_DOWN;
    if (b0 & 0x80u) gp->wButtons |= XINPUT_GAMEPAD_DPAD_LEFT;

    if (b1 & 0x04u) gp->wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
    if (b1 & 0x08u) gp->wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
    if (b1 & 0x10u) gp->wButtons |= XINPUT_GAMEPAD_Y;
    if (b1 & 0x20u) gp->wButtons |= XINPUT_GAMEPAD_B;
    if (b1 & 0x40u) gp->wButtons |= XINPUT_GAMEPAD_A;
    if (b1 & 0x80u) gp->wButtons |= XINPUT_GAMEPAD_X;

    *guide = ((b2 & 0x01u) != 0) ? TRUE : FALSE;

    gp->sThumbLX      = u8_to_s16_axis(r[6], FALSE);
    gp->sThumbLY      = u8_to_s16_axis(r[7], TRUE);
    gp->sThumbRX      = u8_to_s16_axis(r[8], FALSE);
    gp->sThumbRY      = u8_to_s16_axis(r[9], TRUE);
    gp->bLeftTrigger  = r[18];
    gp->bRightTrigger = r[19];
    if (gp->bLeftTrigger == 0 && (b1 & 0x01u))  gp->bLeftTrigger  = 255u;
    if (gp->bRightTrigger == 0 && (b1 & 0x02u)) gp->bRightTrigger = 255u;
    return TRUE;
}

/* --- Xbox One S / Series X|S over BLE HOGP (Input Report 0x01, 15 or 16 bytes) --- */
static BOOL parse_xbox_ble(const uint8_t* r, uint16_t len, XINPUT_GAMEPAD* gp, BOOL* guide) {
    const uint8_t* p = r;
    uint16_t lx, ly, rx, ry, lt, rt;
    uint8_t  hat, b0, b1;
    BOOL     oldFw = FALSE;

    /* BTstack keeps the report ID. After it, 16 bytes = current firmware, 15 = old firmware (controller report #150) */
    if (len >= 16u && r[0] == 0x01u) {
        oldFw = (len == 16u) ? TRUE : FALSE;
        p     = &r[1];
        len   = (uint16_t)(len - 1u);
    }
    if (len < 15u) {
        return FALSE;
    }

    lx = (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
    ly = (uint16_t)((uint16_t)p[2] | ((uint16_t)p[3] << 8));
    rx = (uint16_t)((uint16_t)p[4] | ((uint16_t)p[5] << 8));
    ry = (uint16_t)((uint16_t)p[6] | ((uint16_t)p[7] << 8));
    lt = (uint16_t)((uint16_t)p[8] | ((uint16_t)(p[9] & 0x03u) << 8));
    rt = (uint16_t)((uint16_t)p[10] | ((uint16_t)(p[11] & 0x03u) << 8));

    gp->sThumbLX      = apply_stick_deadzone(u16_to_s16_axis(lx, FALSE), 2300);
    gp->sThumbLY      = apply_stick_deadzone(u16_to_s16_axis(ly, TRUE),  2300);
    gp->sThumbRX      = apply_stick_deadzone(u16_to_s16_axis(rx, FALSE), 2300);
    gp->sThumbRY      = apply_stick_deadzone(u16_to_s16_axis(ry, TRUE),  2300);
    gp->bLeftTrigger  = (BYTE)(lt >> 2);
    gp->bRightTrigger = (BYTE)(rt >> 2);

    hat = p[12];
    if (hat >= 1u && hat <= 8u) {
        gp->wButtons |= hat_0to7_to_dpad((uint8_t)(hat - 1u));
    }

    b0 = p[13];
    b1 = p[14];
    if (oldFw) { /* 10 buttons in a row; Guide comes in report 2 (BtHid_ParseConsumerKeys) */
        static const WORD row[10] = {
            XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y, XINPUT_GAMEPAD_LEFT_SHOULDER,
            XINPUT_GAMEPAD_RIGHT_SHOULDER, XINPUT_GAMEPAD_BACK, XINPUT_GAMEPAD_START, XINPUT_GAMEPAD_LEFT_THUMB,
            XINPUT_GAMEPAD_RIGHT_THUMB };
        uint16_t bits = (uint16_t)((uint16_t)b0 | ((uint16_t)b1 << 8));
        int      i;
        for (i = 0; i < 10; i++) {
            if (bits & (1u << i)) gp->wButtons |= row[i];
        }
        return TRUE;
    }
    if (b0 & 0x01u) gp->wButtons |= XINPUT_GAMEPAD_A;
    if (b0 & 0x02u) gp->wButtons |= XINPUT_GAMEPAD_B;
    if (b0 & 0x08u) gp->wButtons |= XINPUT_GAMEPAD_X;
    if (b0 & 0x10u) gp->wButtons |= XINPUT_GAMEPAD_Y;
    if (b0 & 0x40u) gp->wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
    if (b0 & 0x80u) gp->wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;

    if (b1 & 0x04u) gp->wButtons |= XINPUT_GAMEPAD_BACK;
    if (b1 & 0x08u) gp->wButtons |= XINPUT_GAMEPAD_START;
    *guide = ((b1 & 0x10u) != 0) ? TRUE : FALSE;
    if (b1 & 0x20u) gp->wButtons |= XINPUT_GAMEPAD_LEFT_THUMB;
    if (b1 & 0x40u) gp->wButtons |= XINPUT_GAMEPAD_RIGHT_THUMB;
    return TRUE;
}

/* --- Fallback parser when SDP returned no HID descriptor (e.g. Android/ShanWan/iPega Report 0x07, 11 bytes) --- */
static BOOL parse_android_no_desc(const uint8_t* r, uint16_t len, XINPUT_GAMEPAD* gp, BOOL* guide) {
    if (len >= 10u && r[0] == 0x07u) {
        /* Standard Android HID Gamepad Report 0x07 (11 bytes):
         * [0]=0x07, [1]=LX, [2]=LY, [3]=RX, [4]=RY, [5]=Hat(0..7), [6]=Btn0, [7]=Btn1, [8]=RT, [9]=LT, [10]=Home
         * (controller reports #27, #88, #114: RT first, and byte 10 = 0xFF while LB is held is not Home) */
        uint8_t hat = r[5] & 0x0Fu;
        uint8_t b0  = r[6];
        uint8_t b1  = r[7];

        gp->sThumbLX = u8_to_s16_axis(r[1], FALSE);
        gp->sThumbLY = u8_to_s16_axis(r[2], TRUE);
        gp->sThumbRX = u8_to_s16_axis(r[3], FALSE);
        gp->sThumbRY = u8_to_s16_axis(r[4], TRUE);

        gp->wButtons |= hat_0to7_to_dpad(hat);
        if (b0 & 0x01u) gp->wButtons |= XINPUT_GAMEPAD_A;
        if (b0 & 0x02u) gp->wButtons |= XINPUT_GAMEPAD_B;
        if (b0 & 0x08u) gp->wButtons |= XINPUT_GAMEPAD_X;
        if (b0 & 0x10u) gp->wButtons |= XINPUT_GAMEPAD_Y;
        if (b0 & 0x40u) gp->wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
        if (b0 & 0x80u) gp->wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;

        if (b1 & 0x04u) gp->wButtons |= XINPUT_GAMEPAD_BACK;
        if (b1 & 0x08u) gp->wButtons |= XINPUT_GAMEPAD_START;
        if (b1 & 0x10u) *guide = TRUE;
        if (b1 & 0x20u) gp->wButtons |= XINPUT_GAMEPAD_LEFT_THUMB;
        if (b1 & 0x40u) gp->wButtons |= XINPUT_GAMEPAD_RIGHT_THUMB;

        gp->bLeftTrigger  = r[9];
        gp->bRightTrigger = r[8];
        if (gp->bLeftTrigger == 0 && (b1 & 0x01u))  gp->bLeftTrigger  = 255u;
        if (gp->bRightTrigger == 0 && (b1 & 0x02u)) gp->bRightTrigger = 255u;
        if (len >= 11u && r[10] == 0x01u) {
            *guide = TRUE;
        }
        return TRUE;
    }
    if (len >= 8u) {
        /* Generic 8-byte HID gamepad fallback (LX, LY, RX, RY, Hat+Btn, Btn1, Btn2) */
        const uint8_t* p = (r[0] <= 0x0Fu && len >= 9u) ? &r[1] : r;
        gp->sThumbLX = u8_to_s16_axis(p[0], FALSE);
        gp->sThumbLY = u8_to_s16_axis(p[1], TRUE);
        gp->sThumbRX = u8_to_s16_axis(p[2], FALSE);
        gp->sThumbRY = u8_to_s16_axis(p[3], TRUE);
        gp->wButtons |= hat_0to7_to_dpad(p[4] & 0x0Fu);
        if (p[4] & 0x10u) gp->wButtons |= XINPUT_GAMEPAD_X;
        if (p[4] & 0x20u) gp->wButtons |= XINPUT_GAMEPAD_A;
        if (p[4] & 0x40u) gp->wButtons |= XINPUT_GAMEPAD_B;
        if (p[4] & 0x80u) gp->wButtons |= XINPUT_GAMEPAD_Y;
        if (p[5] & 0x01u) gp->wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
        if (p[5] & 0x02u) gp->wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
        if (p[5] & 0x04u) gp->bLeftTrigger  = 255u;
        if (p[5] & 0x08u) gp->bRightTrigger = 255u;
        if (p[5] & 0x10u) gp->wButtons |= XINPUT_GAMEPAD_BACK;
        if (p[5] & 0x20u) gp->wButtons |= XINPUT_GAMEPAD_START;
        if (p[5] & 0x40u) gp->wButtons |= XINPUT_GAMEPAD_LEFT_THUMB;
        if (p[5] & 0x80u) gp->wButtons |= XINPUT_GAMEPAD_RIGHT_THUMB;
        return TRUE;
    }
    return FALSE;
}

/* Wired PC / Switch-style USB pads (HORI-style descriptor): buttons 5-13 = LB RB LT RT Back Start LS RS Guide and
 * the face buttons in the vendor's order, mapped by position (bottom = A) as for the Switch Pro and SDL's controller db.
 * shortcut: only pads with a "Send my controller" report; add VID:PIDs as reports arrive. */
typedef struct _BT_PC_PAD { uint16_t vid, pid; WORD faces[4]; } BT_PC_PAD;
static const BT_PC_PAD g_pcPads[] = {
    { 0x2563u, 0x0575u, { XINPUT_GAMEPAD_Y, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_X } }, /* ShanWan PS3/PC (#75) */
    { 0x0079u, 0x0006u, { XINPUT_GAMEPAD_Y, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_X } }, /* DragonRise (#61, faces from SDL) */
    { 0x0E6Fu, 0x0180u, { XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_Y } }, /* PDP Faceoff, Switch (#80) */
};

/* --- Generic HID Parser using BTstack's btstack_hid_parser (8BitDo D-Input / generic BT) --- */
static BOOL parse_generic_hid(const uint8_t* r, uint16_t len, const uint8_t* desc, uint16_t descLen, XINPUT_GAMEPAD* gp, BOOL* guide,
                              const WORD* pcFaces, BOOL button3Home) {
    btstack_hid_parser_t parser;
    uint16_t usagePage, usage;
    int32_t  value;
    BOOL     parsedAny = FALSE;

    int      maxFields = 128;

    if (desc == NULL || descLen < 4u || (desc[0] != 0x05u && desc[0] != 0x06u)) {
        return parse_android_no_desc(r, len, gp, guide);
    }
    while (descLen > 0u && desc[descLen - 1u] == 0x00u) {
        descLen--;
    }
    if (descLen < 4u) {
        return parse_android_no_desc(r, len, gp, guide);
    }

    btstack_hid_parser_init(&parser, desc, descLen, HID_REPORT_TYPE_INPUT, r, len);
    while (maxFields-- > 0 && btstack_hid_parser_has_more(&parser)) {
        btstack_hid_parser_get_field(&parser, &usagePage, &usage, &value);
        /* Only gamepad fields count: a keyboard/consumer report (other report ID) parses to an all-zero
         * pad and would wipe a held button or stick. */
        if ((usagePage == 0x01u && ((usage >= 0x30u && usage <= 0x35u) || usage == 0x39u)) ||
            usagePage == 0x02u || usagePage == 0x09u) {
            parsedAny = TRUE;
        }

        if (usagePage == 0x01u) { /* Generic Desktop */
            int32_t logMin = parser.usage_iterator.global_logical_minimum;
            int32_t logMax = parser.usage_iterator.global_logical_maximum;
            int32_t scaled = 0;
            int32_t axisValue = value; /* hat keeps raw value: null state 0x0F must not clamp to direction 7 */

            if (logMax > logMin) {
                if (axisValue < logMin) axisValue = logMin;
                if (axisValue > logMax) axisValue = logMax;
                scaled = (int32_t)(((int64_t)(axisValue - logMin) * 65535LL) / (int64_t)(logMax - logMin)) - 32768;
            }
            if (scaled > 32767)  scaled = 32767;
            if (scaled < -32767) scaled = -32767;

            switch (usage) {
                case 0x30u: gp->sThumbLX = (SHORT)scaled; break;
                case 0x31u: gp->sThumbLY = (SHORT)(-scaled); break;
                case 0x32u: gp->sThumbRX = (SHORT)scaled; break;
                case 0x35u: gp->sThumbRY = (SHORT)(-scaled); break;
                case 0x33u: gp->bLeftTrigger  = (BYTE)((scaled + 32768) >> 8); break;
                case 0x34u: gp->bRightTrigger = (BYTE)((scaled + 32768) >> 8); break;
                case 0x39u: /* Hat Switch */
                    if (value >= logMin && value <= logMin + 7) {
                        gp->wButtons |= hat_0to7_to_dpad((uint8_t)(value - logMin));
                    }
                    break;
                default: break;
            }
        } else if (usagePage == 0x02u) { /* Simulation Controls (8BitDo / modern D-Input triggers) */
            int32_t logMin = parser.usage_iterator.global_logical_minimum;
            int32_t logMax = parser.usage_iterator.global_logical_maximum;
            BYTE    trig   = 0;
            if (logMax > logMin) {
                if (value < logMin) value = logMin;
                if (value > logMax) value = logMax;
                trig = (BYTE)(((int64_t)(value - logMin) * 255LL) / (int64_t)(logMax - logMin));
            }
            if (usage == 0xC5u) {
                if (trig > gp->bLeftTrigger) gp->bLeftTrigger = trig;  /* Brake -> LT */
            } else if (usage == 0xC4u) {
                if (trig > gp->bRightTrigger) gp->bRightTrigger = trig; /* Accelerator -> RT */
            }
        } else if (usagePage == 0x09u && value != 0 && pcFaces != NULL) { /* Buttons, PC / Switch USB order */
            switch (usage) {
                case 1u: case 2u: case 3u: case 4u: gp->wButtons |= pcFaces[usage - 1u]; break;
                case 5u:  gp->wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER; break;
                case 6u:  gp->wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER; break;
                case 7u:  gp->bLeftTrigger  = 255u; break;
                case 8u:  gp->bRightTrigger = 255u; break;
                case 9u:  gp->wButtons |= XINPUT_GAMEPAD_BACK; break;
                case 10u: gp->wButtons |= XINPUT_GAMEPAD_START; break;
                case 11u: gp->wButtons |= XINPUT_GAMEPAD_LEFT_THUMB; break;
                case 12u: gp->wButtons |= XINPUT_GAMEPAD_RIGHT_THUMB; break;
                case 13u: *guide = TRUE; break;
                default:  break;
            }
        } else if (usagePage == 0x09u && value != 0) { /* Buttons (standard Android/8BitDo D-Input order) */
            switch (usage) {
                case 1u:  gp->wButtons |= XINPUT_GAMEPAD_A; break;
                case 2u:  gp->wButtons |= XINPUT_GAMEPAD_B; break;
                case 3u:  if (button3Home) *guide = TRUE; break; /* 8BitDo Home (#98, same in SDL) */
                case 4u:  gp->wButtons |= XINPUT_GAMEPAD_X; break;
                case 5u:  gp->wButtons |= XINPUT_GAMEPAD_Y; break;
                case 7u:  gp->wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER; break;
                case 8u:  gp->wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER; break;
                case 9u:  gp->bLeftTrigger  = 255u; break;
                case 10u: gp->bRightTrigger = 255u; break;
                case 11u: gp->wButtons |= XINPUT_GAMEPAD_BACK; break;
                case 12u: gp->wButtons |= XINPUT_GAMEPAD_START; break;
                case 13u: *guide = TRUE; break;
                case 14u: gp->wButtons |= XINPUT_GAMEPAD_LEFT_THUMB; break;
                case 15u: gp->wButtons |= XINPUT_GAMEPAD_RIGHT_THUMB; break;
                default:  break;
            }
        }
    }
    return parsedAny;
}

uint8_t BtHid_ParseConsumerKeys(const uint8_t* r, uint16_t len, const uint8_t* desc, uint16_t descLen) {
    btstack_hid_parser_t parser;
    uint16_t usagePage, usage;
    int32_t  value;
    uint8_t  keys    = 0;
    BOOL     present = FALSE;
    int      maxFields = 128;

    if (r == NULL || len == 0u || desc == NULL) {
        return BT_CKEY_ABSENT;
    }
    while (descLen > 0u && desc[descLen - 1u] == 0x00u) { /* same padding trim as parse_generic_hid */
        descLen--;
    }
    if (descLen < 4u) {
        return BT_CKEY_ABSENT;
    }
    btstack_hid_parser_init(&parser, desc, descLen, HID_REPORT_TYPE_INPUT, r, len);
    while (maxFields-- > 0 && btstack_hid_parser_has_more(&parser)) {
        /* Array fields report the selected usage as the value, so they always "carry" every key */
        uint32_t flags   = (uint32_t)parser.descriptor_usage_item.descriptor_item.item_value;
        BOOL     isArray = (flags & 2u) == 0u;
        btstack_hid_parser_get_field(&parser, &usagePage, &usage, &value);
        if ((flags & 1u) != 0u) { /* constant padding */
            continue;
        }
        if (usagePage == 0x01u && usage == 0x85u) { /* System Main Menu: Guide of old Xbox firmware */
            present = TRUE;
            if (value != 0) keys |= BT_CKEY_HOME;
            continue;
        }
        if (usagePage != 0x0Cu) {
            continue;
        }
        if (isArray) {
            present = TRUE;
        }
        if (usage == 0x223u || usage == 0x224u || usage == 0x40u) {
            present = TRUE;
            if (value != 0) {
                keys |= (usage == 0x223u) ? BT_CKEY_HOME : (usage == 0x224u) ? BT_CKEY_BACK : BT_CKEY_MENU;
            }
        }
    }
    return present ? keys : BT_CKEY_ABSENT;
}

BOOL BtHid_ParseReport(
    BT360_PAD_TYPE  padType,
    const uint8_t*  report,
    uint16_t        reportLen,
    const uint8_t*  hidDescriptor,
    uint16_t        hidDescriptorLen,
    XINPUT_GAMEPAD* outGamepad,
    BOOL*           outGuide
) {
    if (report == NULL || reportLen == 0 || outGamepad == NULL || outGuide == NULL) {
        return FALSE;
    }

    memset(outGamepad, 0, sizeof(*outGamepad));
    *outGuide = FALSE;

    switch (padType) {
        case BT_PAD_DS4:         return parse_ds4(report, reportLen, outGamepad, outGuide);
        case BT_PAD_DUALSENSE:   return parse_dualsense(report, reportLen, outGamepad, outGuide);
        case BT_PAD_SWITCH_PRO:  return parse_switch_pro(report, reportLen, outGamepad, outGuide);
        case BT_PAD_DS3:         return parse_ds3(report, reportLen, outGamepad, outGuide);
        case BT_PAD_XBOX_BLE:    return parse_xbox_ble(report, reportLen, outGamepad, outGuide);
        case BT_PAD_GENERIC_HID:
        default:                 return parse_generic_hid(report, reportLen, hidDescriptor, hidDescriptorLen, outGamepad, outGuide, NULL, TRUE);
    }
}

BOOL BtHid_ParseUsbReport(BT360_PAD_TYPE padType, uint16_t vid, uint16_t pid, const uint8_t* report, uint16_t reportLen,
                          const uint8_t* hidDescriptor, uint16_t hidDescriptorLen, XINPUT_GAMEPAD* outGamepad, BOOL* outGuide) {
    ULONG i;
    if (padType == BT_PAD_GENERIC_HID && report != NULL && reportLen != 0 && outGamepad != NULL && outGuide != NULL) {
        const WORD* faces = NULL;
        for (i = 0; i < sizeof(g_pcPads) / sizeof(g_pcPads[0]); i++) {
            if (g_pcPads[i].vid == vid && g_pcPads[i].pid == pid) faces = g_pcPads[i].faces;
        }
        memset(outGamepad, 0, sizeof(*outGamepad));
        *outGuide = FALSE;
        /* button 3 is a face button on many USB pads: never Home there */
        return parse_generic_hid(report, reportLen, hidDescriptor, hidDescriptorLen, outGamepad, outGuide, faces, FALSE);
    }
    return BtHid_ParseReport(padType, report, reportLen, hidDescriptor, hidDescriptorLen, outGamepad, outGuide);
}

int BtHid_BatteryLevel(uint8_t batteryInfo) {
    uint8_t pct = (uint8_t)(batteryInfo & 0x7Fu);
    if (batteryInfo == 0xFFu) return -1;
    return (pct >= 70u) ? 3 : (pct >= 40u) ? 2 : (pct >= 15u) ? 1 : 0;
}

BOOL BtHid_PadInUse(const XINPUT_GAMEPAD* gp, BOOL guide) {
    const int s = 12000; /* worn sticks rest well below this */
    return (guide || gp->wButtons != 0u || gp->bLeftTrigger > 30u || gp->bRightTrigger > 30u ||
            gp->sThumbLX > s || gp->sThumbLX < -s || gp->sThumbLY > s || gp->sThumbLY < -s ||
            gp->sThumbRX > s || gp->sThumbRX < -s || gp->sThumbRY > s || gp->sThumbRY < -s) ? TRUE : FALSE;
}

uint8_t BtHid_ExtractBattery(BT360_PAD_TYPE padType, const uint8_t* report, uint16_t reportLen) {
    if (report == NULL || reportLen == 0u) {
        return 0xFFu;
    }

    switch (padType) {
        case BT_PAD_DS4: {
            uint8_t st;
            uint8_t raw;
            uint8_t pct;
            BOOL    chg;
            if (report[0] == 0x11u && reportLen > 32u) {
                st = report[32];
            } else if (report[0] == 0x01u && reportLen > 30u) {
                st = report[30];
            } else {
                return 0xFFu;
            }
            chg = ((st & 0x10u) != 0u) ? TRUE : FALSE;
            raw = (uint8_t)(st & 0x0Fu);
            pct = (uint8_t)(chg ? (raw <= 10u ? raw * 10u : 100u)
                                : (raw < 10u ? raw * 10u + 5u : 100u));
            if (pct > 100u) pct = 100u;
            return (uint8_t)(pct | (chg ? 0x80u : 0u));
        }

        case BT_PAD_DUALSENSE: {
            uint8_t st;
            uint8_t raw;
            uint8_t chgState;
            uint8_t pct;
            if (report[0] == 0x31u && reportLen > 54u) {
                st = report[54];
            } else if (report[0] == 0x01u && reportLen > 53u) {
                st = report[53];
            } else {
                return 0xFFu;
            }
            raw      = (uint8_t)(st & 0x0Fu);
            chgState = (uint8_t)((st >> 4) & 0x0Fu);
            pct      = (uint8_t)(raw < 10u ? raw * 10u + 5u : 100u);
            if (chgState == 0x02u) pct = 100u;
            if (pct > 100u) pct = 100u;
            return (uint8_t)(pct | ((chgState == 0x01u || chgState == 0x02u) ? 0x80u : 0u));
        }

        case BT_PAD_SWITCH_PRO: {
            static const uint8_t swPct[5] = { 0u, 10u, 35u, 65u, 100u };
            uint8_t pwr;
            uint8_t lvl;
            BOOL    chg;
            if (report[0] != 0x30u || reportLen <= 2u) {
                return 0xFFu;
            }
            pwr = report[2];
            chg = (((pwr >> 4) & 0x01u) != 0u) ? TRUE : FALSE;
            lvl = (uint8_t)((pwr >> 5) & 0x07u);
            if (lvl > 4u) lvl = 4u;
            return (uint8_t)(swPct[lvl] | (chg ? 0x80u : 0u));
        }

        case BT_PAD_DS3: {
            static const uint8_t ds3Pct[6] = { 0u, 5u, 25u, 50u, 75u, 100u };
            uint8_t b;
            if (report[0] != 0x01u || reportLen <= 30u) {
                return 0xFFu;
            }
            b = report[30];
            if (b == 0xEEu || b == 0xEFu) return (uint8_t)(100u | 0x80u);
            if (b <= 5u) return ds3Pct[b];
            return 0xFFu;
        }

        default:
            return 0xFFu;
    }
}

uint16_t BtHid_BuildDs4Rumble(uint8_t* outBuf, uint16_t cap, uint8_t playerIndex, uint8_t left, uint8_t right) {
    static const uint8_t playerRgb[4][3] = {
        { 0x00u, 0x38u, 0x0Au }, /* P1: Xbox Green */
        { 0x00u, 0x1Eu, 0x48u }, /* P2: Xbox Blue  */
        { 0x48u, 0x08u, 0x08u }, /* P3: Red        */
        { 0x48u, 0x30u, 0x00u }  /* P4: Amber/Gold */
    };
    uint8_t  idx = (playerIndex < 4u) ? playerIndex : 0u;
    uint32_t crc;
    if (outBuf == NULL || cap < 78u) {
        return 0;
    }
    memset(outBuf, 0, 78u);
    outBuf[0] = 0x11u; /* BT Report ID */
    outBuf[1] = 0xC8u; /* 8ms (125 Hz) poll rate + HID — avoids flooding CSR8510 ACL buffers! */
    outBuf[3] = 0x03u; /* Enable rumble + lightbar */
    outBuf[6] = right; /* Weak/right motor */
    outBuf[7] = left;  /* Strong/left motor */
    outBuf[8] = playerRgb[idx][0];
    outBuf[9] = playerRgb[idx][1];
    outBuf[10]= playerRgb[idx][2];
    crc = bt_crc32_seed(0xA2u, outBuf, 74u);
    outBuf[74] = (uint8_t)(crc & 0xFFu);
    outBuf[75] = (uint8_t)((crc >> 8) & 0xFFu);
    outBuf[76] = (uint8_t)((crc >> 16) & 0xFFu);
    outBuf[77] = (uint8_t)((crc >> 24) & 0xFFu);
    return 78u;
}

uint16_t BtHid_BuildDs4UsbRumble(uint8_t* outBuf, uint16_t cap, uint8_t left, uint8_t right) {
    if (outBuf == NULL || cap < 32u) {
        return 0;
    }
    memset(outBuf, 0, 32u);
    outBuf[0] = 0x05u; /* USB Output Report ID 0x05 */
    outBuf[1] = 0xFFu; /* Enable rumble + lightbar */
    outBuf[4] = right; /* Weak/right motor */
    outBuf[5] = left;  /* Strong/left motor */
    outBuf[6] = 0x00u; /* Lightbar R */
    outBuf[7] = 0x30u; /* Lightbar G (Xbox green) */
    outBuf[8] = 0x08u; /* Lightbar B */
    return 32u;
}

uint16_t BtHid_BuildDualSenseRumble(uint8_t* outBuf, uint16_t cap, uint8_t playerIndex, uint8_t left, uint8_t right) {
    static const uint8_t playerRgb[4][3] = {
        { 0x00u, 0x40u, 0x10u }, /* P1: Xbox Green */
        { 0x00u, 0x22u, 0x50u }, /* P2: Xbox Blue  */
        { 0x50u, 0x0Au, 0x0Au }, /* P3: Red        */
        { 0x50u, 0x36u, 0x00u }  /* P4: Amber/Gold */
    };
    static const uint8_t playerLed[4] = { 0x04u, 0x0Au, 0x15u, 0x1Bu };
    uint8_t  idx = (playerIndex < 4u) ? playerIndex : 0u;
    uint32_t crc;
    if (outBuf == NULL || cap < 78u) {
        return 0;
    }
    memset(outBuf, 0, 78u);
    outBuf[0] = 0x31u; /* DualSense BT Output Report */
    outBuf[1] = 0x02u; /* BT tag */
    outBuf[2] = 0x03u; /* Valid flag 0: rumble emulation */
    outBuf[3] = 0x14u; /* Valid flag 1: lightbar (0x04) + player LEDs (0x10) */
    outBuf[4] = right; /* Right motor */
    outBuf[5] = left;  /* Left motor */
    outBuf[45]= playerLed[idx];
    outBuf[46]= playerRgb[idx][0];
    outBuf[47]= playerRgb[idx][1];
    outBuf[48]= playerRgb[idx][2];
    crc = bt_crc32_seed(0xA2u, outBuf, 74u);
    outBuf[74] = (uint8_t)(crc & 0xFFu);
    outBuf[75] = (uint8_t)((crc >> 8) & 0xFFu);
    outBuf[76] = (uint8_t)((crc >> 16) & 0xFFu);
    outBuf[77] = (uint8_t)((crc >> 24) & 0xFFu);
    return 78u;
}

uint16_t BtHid_BuildDualSenseUsbRumble(uint8_t* outBuf, uint16_t cap, uint8_t left, uint8_t right) {
    if (outBuf == NULL || cap < 48u) {
        return 0;
    }
    memset(outBuf, 0, 48u);
    outBuf[0]  = 0x02u; /* USB Output Report ID 0x02 */
    outBuf[1]  = 0x03u; /* Valid flag 0: rumble emulation */
    outBuf[2]  = 0x04u; /* Valid flag 1: lightbar */
    outBuf[3]  = right; /* Right motor */
    outBuf[4]  = left;  /* Left motor */
    outBuf[45] = 0x00u; /* Lightbar R */
    outBuf[46] = 0x40u; /* Lightbar G */
    outBuf[47] = 0x10u; /* Lightbar B */
    return 48u;
}

uint16_t BtHid_BuildDs3LedRumble(uint8_t* outBuf, uint16_t cap, uint8_t playerIndex, uint8_t left, uint8_t right) {
    static const uint8_t ledBit[4] = { 0x02u, 0x04u, 0x08u, 0x10u };
    if (outBuf == NULL || cap < 49u) {
        return 0;
    }
    memset(outBuf, 0, 49u);
    outBuf[0]  = 0x01u; /* Output Report ID 0x01 */
    outBuf[1]  = 0x00u;
    outBuf[2]  = (right > 0) ? 0xFEu : 0x00u; /* Right motor duration */
    outBuf[3]  = (right > 0) ? 0x01u : 0x00u; /* Right motor on/off */
    outBuf[4]  = (left  > 0) ? 0xFEu : 0x00u; /* Left motor duration */
    outBuf[5]  = left;                         /* Left motor strength */
    outBuf[10] = ledBit[playerIndex & 3u];     /* Player 1..4 LED */
    /* LED 4..1 blink config: solid on */
    outBuf[11] = 0xFFu; outBuf[12] = 0x27u; outBuf[13] = 0x10u; outBuf[14] = 0x00u; outBuf[15] = 0x32u;
    outBuf[16] = 0xFFu; outBuf[17] = 0x27u; outBuf[18] = 0x10u; outBuf[19] = 0x00u; outBuf[20] = 0x32u;
    outBuf[21] = 0xFFu; outBuf[22] = 0x27u; outBuf[23] = 0x10u; outBuf[24] = 0x00u; outBuf[25] = 0x32u;
    outBuf[26] = 0xFFu; outBuf[27] = 0x27u; outBuf[28] = 0x10u; outBuf[29] = 0x00u; outBuf[30] = 0x32u;
    return 49u;
}

uint16_t BtHid_BuildXboxBleRumble(uint8_t* outBuf, uint16_t cap, uint8_t left, uint8_t right) {
    if (outBuf == NULL || cap < 8u) {
        return 0;
    }
    outBuf[0] = 0x03u; /* Enable main left + right motors */
    outBuf[1] = 0x00u; /* Left trigger motor */
    outBuf[2] = 0x00u; /* Right trigger motor */
    outBuf[3] = (uint8_t)((uint16_t)left * 100u / 255u);
    outBuf[4] = (uint8_t)((uint16_t)right * 100u / 255u);
    outBuf[5] = 0xFFu; /* Duration */
    outBuf[6] = 0x00u; /* Delay */
    outBuf[7] = 0x00u; /* Loop count */
    return 8u;
}

uint16_t BtHid_BuildSwitchProSubcmd(uint8_t* outBuf, uint16_t cap, uint8_t packetCounter,
                                    uint8_t subcmd, const uint8_t* arg, uint8_t argLen) {
    if (outBuf == NULL || cap < (uint16_t)(11u + argLen)) {
        return 0;
    }
    memset(outBuf, 0, (size_t)(11u + argLen));
    outBuf[0]  = 0x01u; /* Output report 0x01: rumble + subcommand */
    outBuf[1]  = (uint8_t)(packetCounter & 0x0Fu);
    /* Neutral rumble data */
    outBuf[2]  = 0x00u; outBuf[3] = 0x01u; outBuf[4] = 0x40u; outBuf[5] = 0x40u;
    outBuf[6]  = 0x00u; outBuf[7] = 0x01u; outBuf[8] = 0x40u; outBuf[9] = 0x40u;
    outBuf[10] = subcmd;
    if (argLen > 0 && arg != NULL) {
        memcpy(&outBuf[11], arg, argLen);
    }
    return (uint16_t)(11u + argLen);
}

static void encode_switch_hd_rumble(uint8_t dst[4], uint8_t strength, BOOL isLowFreq) {
    if (strength < 8u) {
        /* Neutral / stop */
        dst[0] = 0x00u; dst[1] = 0x01u; dst[2] = 0x40u; dst[3] = 0x40u;
        return;
    }
    /* Map 8..255 to Switch HD Rumble encoded amplitude (0x04..0x64) */
    {
        uint8_t amp = (uint8_t)(4u + ((uint32_t)strength * 96u) / 255u);
        uint16_t hf = isLowFreq ? 0x0000u : 0x0180u; /* ~320 Hz high band */
        uint8_t  hfAmp = isLowFreq ? 0x00u : (uint8_t)((amp & 0x7Fu) << 1);
        uint8_t  lf = isLowFreq ? 0x3Eu : 0x40u;     /* ~160 Hz low band */
        uint8_t  lfAmp = isLowFreq ? (uint8_t)(0x40u + (amp >> 1)) : 0x40u;

        dst[0] = (uint8_t)(hf & 0xFFu);
        dst[1] = (uint8_t)(hfAmp + ((hf >> 8) & 0x01u));
        dst[2] = (uint8_t)(lf + ((lfAmp >> 7) & 0x01u));
        dst[3] = (uint8_t)(lfAmp & 0x7Fu);
    }
}

uint16_t BtHid_BuildSwitchProRumble(uint8_t* outBuf, uint16_t cap, uint8_t packetCounter,
                                    uint8_t left, uint8_t right) {
    if (outBuf == NULL || cap < 10u) {
        return 0;
    }
    outBuf[0] = 0x10u; /* Output report 0x10: rumble only */
    outBuf[1] = (uint8_t)(packetCounter & 0x0Fu);
    encode_switch_hd_rumble(&outBuf[2], left,  TRUE);
    encode_switch_hd_rumble(&outBuf[6], right, FALSE);
    return 10u;
}
