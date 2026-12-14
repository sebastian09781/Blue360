/* Host check of the generic HID parser against real descriptors (GameSir from PR #1).
 * Run: powershell -File tools\hosttest\run.ps1 */
#include <stdio.h>
#include "bt360_hid_parse.h"

static int g_fail = 0;

/* BTstack hooks the plugin provides on the console */
extern "C" void bt360_btstack_assert_failed(const char* file, int line) { printf("ASSERT %s:%d\n", file, line); g_fail++; }
extern "C" void hci_dump_log(int log_level, const char* format, ...) { (void)log_level; (void)format; }
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); g_fail++; } } while (0)

static uint8_t keys(const uint8_t* r, uint16_t n, const uint8_t* d, uint16_t dl) {
    return BtHid_ParseConsumerKeys(r, n, d, dl);
}

int main(void) {
    uint16_t t4Len, novaLen;
    const uint8_t* t4   = BtHid_KnownDescriptor("GameSir-T4Pro", &t4Len);
    const uint8_t* nova = BtHid_KnownDescriptor("Gamesir-Nova Lite", &novaLen);
    /* plain Consumer array (Usage 0..0x29C, 16 bit) as many Android pads send it */
    static const uint8_t arr[] = { 0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x03, 0x15, 0x00, 0x26, 0x9C, 0x02,
                                   0x19, 0x00, 0x2A, 0x9C, 0x02, 0x75, 0x10, 0x95, 0x01, 0x81, 0x00, 0xC0 };
    XINPUT_GAMEPAD gp;
    BOOL guide;

    CHECK(t4 != NULL && nova != NULL);

    /* T4 Pro: report 2 = Consumer bits CD B6 B5 EA E9 B8 224 223 */
    { uint8_t r[] = { 0x02, 0x80 }; CHECK(keys(r, 2, t4, t4Len) == BT_CKEY_HOME); }
    { uint8_t r[] = { 0x02, 0x40 }; CHECK(keys(r, 2, t4, t4Len) == BT_CKEY_BACK); }
    { uint8_t r[] = { 0x02, 0x01 }; CHECK(keys(r, 2, t4, t4Len) == 0); }
    { uint8_t r[] = { 0x02, 0x00 }; CHECK(keys(r, 2, t4, t4Len) == 0); }
    { uint8_t r[] = { 0x02, 0x80 }; /* consumer-only report must not replace the pad state */
      CHECK(!BtHid_ParseReport(BT_PAD_GENERIC_HID, r, 2, t4, t4Len, &gp, &guide)); }
    /* T4 Pro: report 7 = gamepad, hat in its null state (0x0F), button 13 (Guide in D-Input) held */
    { uint8_t r[] = { 0x07, 0x80, 0x80, 0x80, 0x80, 0x0F, 0x00, 0x10, 0x00, 0x00, 0x00 };
      CHECK(keys(r, sizeof(r), t4, t4Len) == BT_CKEY_ABSENT);
      CHECK(BtHid_ParseReport(BT_PAD_GENERIC_HID, r, sizeof(r), t4, t4Len, &gp, &guide));
      CHECK((gp.wButtons & 0x000Fu) == 0); /* no D-pad from a released hat */
      CHECK(guide); }
    { uint8_t r[] = { 0x07, 0x80, 0x80, 0x80, 0x80, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00 }; /* hat up + button 1 */
      CHECK(BtHid_ParseReport(BT_PAD_GENERIC_HID, r, sizeof(r), t4, t4Len, &gp, &guide));
      CHECK(gp.wButtons == (XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_A)); }

    /* Nova Lite: report 3 = Consumer 40 223 224 65 (kbd 46) 8F EA E9 */
    { uint8_t r[] = { 0x03, 0x02, 0x00 }; CHECK(keys(r, 3, nova, novaLen) == BT_CKEY_HOME); }
    { uint8_t r[] = { 0x03, 0x04, 0x00 }; CHECK(keys(r, 3, nova, novaLen) == BT_CKEY_BACK); }
    { uint8_t r[] = { 0x03, 0x01, 0x00 }; CHECK(keys(r, 3, nova, novaLen) == BT_CKEY_MENU); }
    { uint8_t r[] = { 0x03, 0x00, 0x00 }; CHECK(keys(r, 3, nova, novaLen) == 0); }
    /* Nova Lite: report 1 = gamepad with its own Consumer bits (30 E9 EA): no Home/Back/Menu there */
    { uint8_t r[] = { 0x01, 0x80, 0x80, 0x80, 0x80, 0x0F, 0x00, 0x00, 0x00, 0x00, 0x07 };
      CHECK(keys(r, sizeof(r), nova, novaLen) == BT_CKEY_ABSENT);
      CHECK(BtHid_ParseReport(BT_PAD_GENERIC_HID, r, sizeof(r), nova, novaLen, &gp, &guide)); }

    /* Consumer array */
    { uint8_t r[] = { 0x03, 0x23, 0x02 }; CHECK(keys(r, 3, arr, sizeof(arr)) == BT_CKEY_HOME); }
    { uint8_t r[] = { 0x03, 0x40, 0x00 }; CHECK(keys(r, 3, arr, sizeof(arr)) == BT_CKEY_MENU); }
    { uint8_t r[] = { 0x03, 0x00, 0x00 }; CHECK(keys(r, 3, arr, sizeof(arr)) == 0); }
    { uint8_t r[] = { 0x03, 0xE9, 0x00 }; CHECK(keys(r, 3, arr, sizeof(arr)) == 0); }

    /* Wired PC / Switch USB pads, descriptors and presses from controller reports #75 and #80 */
    {
        static const uint8_t shanwan[] = { /* 2563:0575 */
            0x05,0x01,0x09,0x05,0xA1,0x01,0x15,0x00,0x25,0x01,0x35,0x00,0x45,0x01,0x75,0x01,0x95,0x0D,0x05,0x09,0x19,0x01,0x29,0x0D,0x81,0x02,0x95,0x03,0x81,0x01,0x05,0x01,
            0x25,0x07,0x46,0x3B,0x01,0x75,0x04,0x95,0x01,0x65,0x14,0x09,0x39,0x81,0x42,0x65,0x00,0x95,0x01,0x81,0x01,0x26,0xFF,0x00,0x46,0xFF,0x00,0x09,0x30,0x09,0x31,0x09,
            0x32,0x09,0x35,0x75,0x08,0x95,0x04,0x81,0x02,0x06,0x00,0xFF,0x09,0x20,0x09,0x21,0x09,0x22,0x09,0x23,0x09,0x24,0x09,0x25,0x09,0x26,0x09,0x27,0x09,0x28,0x09,0x29,
            0x09,0x2A,0x09,0x2B,0x95,0x0C,0x81,0x02,0x0A,0x21,0x26,0x95,0x08,0xB1,0x02,0x0A,0x21,0x26,0x91,0x02,0x26,0xFF,0x03,0x46,0xFF,0x03,0x09,0x2C,0x09,0x2D,0x09,0x2E,
            0x09,0x2F,0x75,0x10,0x95,0x04,0x81,0x02,0xC0 };
        static const uint8_t pdp[] = { /* 0E6F:0180 */
            0x05,0x01,0x09,0x05,0xA1,0x01,0x15,0x00,0x25,0x01,0x35,0x00,0x45,0x01,0x75,0x01,0x95,0x0E,0x05,0x09,0x19,0x01,0x29,0x0E,0x81,0x02,0x95,0x02,0x81,0x01,0x05,0x01,
            0x25,0x07,0x46,0x3B,0x01,0x75,0x04,0x95,0x01,0x65,0x14,0x09,0x39,0x81,0x42,0x65,0x00,0x95,0x01,0x81,0x01,0x26,0xFF,0x00,0x46,0xFF,0x00,0x09,0x30,0x09,0x31,0x09,
            0x32,0x09,0x35,0x75,0x08,0x95,0x04,0x81,0x02,0x75,0x08,0x95,0x01,0x81,0x01,0xC0 };
        uint8_t r[27] = { 0x00, 0x00, 0x08, 0x80, 0x80, 0x80, 0x80 }; /* at rest, hat released */
        struct { uint8_t b0, b1; WORD btn; BYTE lt, rt; } sw[] = {
            { 0x04, 0, XINPUT_GAMEPAD_A, 0, 0 }, { 0x02, 0, XINPUT_GAMEPAD_B, 0, 0 }, { 0x08, 0, XINPUT_GAMEPAD_X, 0, 0 },
            { 0x01, 0, XINPUT_GAMEPAD_Y, 0, 0 }, { 0x10, 0, XINPUT_GAMEPAD_LEFT_SHOULDER, 0, 0 },
            { 0x20, 0, XINPUT_GAMEPAD_RIGHT_SHOULDER, 0, 0 }, { 0x40, 0, 0, 255, 0 }, { 0x80, 0, 0, 0, 255 },
            { 0, 0x01, XINPUT_GAMEPAD_BACK, 0, 0 }, { 0, 0x02, XINPUT_GAMEPAD_START, 0, 0 },
            { 0, 0x04, XINPUT_GAMEPAD_LEFT_THUMB, 0, 0 }, { 0, 0x08, XINPUT_GAMEPAD_RIGHT_THUMB, 0, 0 } };
        unsigned i;
        for (i = 0; i < sizeof(sw) / sizeof(sw[0]); i++) {
            r[0] = sw[i].b0; r[1] = sw[i].b1;
            CHECK(BtHid_ParseUsbReport(BT_PAD_GENERIC_HID, 0x2563, 0x0575, r, sizeof(r), shanwan, sizeof(shanwan), &gp, &guide));
            CHECK(gp.wButtons == sw[i].btn && gp.bLeftTrigger == sw[i].lt && gp.bRightTrigger == sw[i].rt && !guide);
        }
        r[0] = 0; r[1] = 0x10; /* Button 13 = Home */
        CHECK(BtHid_ParseUsbReport(BT_PAD_GENERIC_HID, 0x2563, 0x0575, r, sizeof(r), shanwan, sizeof(shanwan), &gp, &guide) && guide);
        /* PDP for Switch: Nintendo Y B A X positions -> X A B Y; ZL = LT; hat null 0x0F */
        { uint8_t p[8] = { 0x02, 0x00, 0x0F, 0x90, 0x80, 0x80, 0x80, 0x00 };
          CHECK(BtHid_ParseUsbReport(BT_PAD_GENERIC_HID, 0x0E6F, 0x0180, p, 8, pdp, sizeof(pdp), &gp, &guide));
          CHECK(gp.wButtons == XINPUT_GAMEPAD_A);
          p[0] = 0x04; BtHid_ParseUsbReport(BT_PAD_GENERIC_HID, 0x0E6F, 0x0180, p, 8, pdp, sizeof(pdp), &gp, &guide);
          CHECK(gp.wButtons == XINPUT_GAMEPAD_B);
          p[0] = 0x01; BtHid_ParseUsbReport(BT_PAD_GENERIC_HID, 0x0E6F, 0x0180, p, 8, pdp, sizeof(pdp), &gp, &guide);
          CHECK(gp.wButtons == XINPUT_GAMEPAD_X);
          p[0] = 0x40; p[2] = 0x00; BtHid_ParseUsbReport(BT_PAD_GENERIC_HID, 0x0E6F, 0x0180, p, 8, pdp, sizeof(pdp), &gp, &guide);
          CHECK(gp.bLeftTrigger == 255 && gp.wButtons == XINPUT_GAMEPAD_DPAD_UP); }
        /* any other VID:PID keeps the Android order (button 1 = A) */
        r[0] = 0x01; r[1] = 0;
        CHECK(BtHid_ParseUsbReport(BT_PAD_GENERIC_HID, 0x1234, 0x5678, r, sizeof(r), shanwan, sizeof(shanwan), &gp, &guide));
        CHECK(gp.wButtons == XINPUT_GAMEPAD_A);
    }

    /* No descriptor: nothing to say */
    { uint8_t r[] = { 0x03, 0x02 }; CHECK(keys(r, 2, NULL, 0) == BT_CKEY_ABSENT); }

    printf(g_fail ? "%d check(s) failed\n" : "all HID parser checks passed\n", g_fail);
    return g_fail != 0;
}
