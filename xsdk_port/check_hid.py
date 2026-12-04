#!/usr/bin/env python3
"""Exercise the actual HID parser with the T4 Pro descriptor captured on Xbox."""
import ctypes
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parent.parent
descriptor = bytes.fromhex('''
05 0C 09 01 A1 01 85 02 15 00 25 01 75 01 95 08
09 CD 09 B6 09 B5 09 EA 09 E9 09 B8 0A 24 02 0A
23 02 81 02 C0 05 01 09 05 A1 01 85 07 09 01 A1
00 09 30 09 31 09 32 09 35 15 00 26 FF 00 75 08
95 04 81 02 C0 09 39 15 00 25 07 35 00 46 3B 01
65 14 75 04 95 01 81 42 75 04 95 01 81 01 05 09
19 01 29 10 15 00 25 01 75 01 95 10 81 02 05 02
15 00 26 FF 00 09 C4 09 C5 95 02 75 08 81 02 75
08 95 01 81 01 C0''')


class Gamepad(ctypes.Structure):
    _fields_ = [('buttons', ctypes.c_uint16), ('lt', ctypes.c_uint8), ('rt', ctypes.c_uint8),
                ('lx', ctypes.c_int16), ('ly', ctypes.c_int16),
                ('rx', ctypes.c_int16), ('ry', ctypes.c_int16)]


with tempfile.TemporaryDirectory(prefix='bt360-hid-') as folder:
    folder = Path(folder)
    stubs = folder / 'stubs.c'
    stubs.write_text('#include <stdlib.h>\nvoid hci_dump_log(int level, const char *format, ...) '
                     '{ (void)level; (void)format; }\n'
                     'void bt360_btstack_assert_failed(const char *file, int line) '
                     '{ (void)file; (void)line; abort(); }\n')
    library = folder / 'hid.so'
    subprocess.run(['cc', '-shared', '-fPIC', '-O2', '-I'+str(root/'xsdk_port'),
                    '-I'+str(root/'src'), '-I'+str(root/'third_party/btstack/src'),
                    str(root/'src/bt360_hid_parse.c'),
                    str(root/'third_party/btstack/src/btstack_hid_parser.c'),
                    str(root/'third_party/btstack/src/btstack_util.c'),
                    str(stubs), '-o', str(library)], check=True)
    lib = ctypes.CDLL(str(library))
    parse = lib.BtHid_ParseReport
    parse.argtypes = [ctypes.c_int, ctypes.c_void_p, ctypes.c_uint16, ctypes.c_void_p,
                      ctypes.c_uint16, ctypes.POINTER(Gamepad), ctypes.POINTER(ctypes.c_int32)]
    parse.restype = ctypes.c_int32
    gp, guide = Gamepad(), ctypes.c_int32()
    neutral = bytes.fromhex('07 80 80 80 80 0F 00 00 00 00 00')
    ok = parse(1, neutral, len(neutral), descriptor, len(descriptor), ctypes.byref(gp), ctypes.byref(guide))
    print('Neutral report:', ok, {name: getattr(gp, name) for name, _ in Gamepad._fields_}, 'guide', guide.value)
    assert ok and not gp.buttons and not gp.lt and not gp.rt and not guide.value
    assert all(abs(getattr(gp, axis)) < 1000 for axis in ['lx','ly','rx','ry'])
    expected_hats = [1, 9, 8, 10, 2, 6, 4, 5] + [0] * 8
    for hat, expected in enumerate(expected_hats):
        report = bytearray(neutral)
        report[5] = hat
        assert parse(1, bytes(report), len(report), descriptor, len(descriptor), ctypes.byref(gp), ctypes.byref(guide))
        assert gp.buttons == expected, (hat, gp.buttons, expected)
    report = bytearray(neutral)
    report[6] = 1  # Button usage 1 = A.
    assert parse(1, bytes(report), len(report), descriptor, len(descriptor), ctypes.byref(gp), ctypes.byref(guide))
    assert gp.buttons == 0x1000
    parse(1, neutral, len(neutral), descriptor, len(descriptor), ctypes.byref(gp), ctypes.byref(guide))
    assert gp.buttons == 0, 'A must release on the next neutral report'
    report = bytearray(neutral)
    report[8], report[9] = 255, 0  # Accelerator = RT, Brake = LT in the descriptor.
    parse(1, bytes(report), len(report), descriptor, len(descriptor), ctypes.byref(gp), ctypes.byref(guide))
    assert gp.rt == 255 and gp.lt == 0
    report[8], report[9] = 0, 255
    parse(1, bytes(report), len(report), descriptor, len(descriptor), ctypes.byref(gp), ctypes.byref(guide))
    assert gp.lt == 255 and gp.rt == 0
    for axis, offset, invert in [('lx',1,False),('ly',2,True),('rx',3,False),('ry',4,True)]:
        for raw in [0, 255]:
            report = bytearray(neutral)
            report[offset] = raw
            parse(1, bytes(report), len(report), descriptor, len(descriptor), ctypes.byref(gp), ctypes.byref(guide))
            value = getattr(gp, axis)
            assert abs(value) >= 30000
            assert (value > 0) == ((raw == 255) != invert), (axis, raw, value)
    print('HID OK: neutral, all 16 hat values, button press/release, triggers and axis endpoints')

    known = lib.BtHid_KnownDescriptor
    known.argtypes = [ctypes.c_char_p, ctypes.POINTER(ctypes.c_uint16)]
    known.restype = ctypes.c_void_p
    cases = [(b'Gamesir-T4pro_09E4', 7, 134, b'\x02\x01'),
             (b'GameSir-Nova Lite', 1, 152, b'\x03\x01\x00')]
    count = 0
    for name, report_id, expected_size, consumer in cases:
        size = ctypes.c_uint16()
        desc = known(name, ctypes.byref(size))
        assert desc and size.value == expected_size, (name, size.value)
        neutral = bytes([report_id, 128, 128, 128, 128, 15, 0, 0, 0, 0, 0])

        def check(report):
            return parse(1, bytes(report), len(report), desc, size.value,
                         ctypes.byref(gp), ctypes.byref(guide))

        for cycle in range(4):  # Same built-in profile remains usable after SDP loss/reboot.
            for usage, expected, is_guide in [(1,0x1000,False),(2,0x2000,False),
                    (4,0x4000,False),(5,0x8000,False),(7,0x100,False),(8,0x200,False),
                    (11,0x20,False),(12,0x10,False),(13,0,True),
                    (14,0x40,False),(15,0x80,False)]:
                report = bytearray(neutral)
                report[6 + (usage-1)//8] = 1 << ((usage-1) % 8)
                assert check(report)
                assert gp.buttons == expected and bool(guide.value) == is_guide, (name, usage, gp.buttons)
                assert check(neutral) and gp.buttons == 0 and guide.value == 0
                count += 2
            for hat, expected in enumerate(expected_hats):
                report = bytearray(neutral)
                report[5] = hat
                assert check(report) and gp.buttons == expected, (name, hat, gp.buttons)
                count += 1
            for index, field in [(8,'rt'), (9,'lt')]:
                for raw in [0, 1, 64, 127, 255]:
                    report = bytearray(neutral)
                    report[index] = raw
                    assert check(report) and getattr(gp, field) == raw
                    count += 1
            for usage, field in [(9,'lt'), (10,'rt')]:
                report = bytearray(neutral)
                report[7] = 1 << (usage - 9)
                assert check(report) and getattr(gp, field) == 255
                count += 1
            for axis, offset, invert in [('lx',1,False),('ly',2,True),('rx',3,False),('ry',4,True)]:
                for raw in [0,128,255]:
                    report = bytearray(neutral)
                    report[offset] = raw
                    assert check(report)
                    value = getattr(gp,axis)
                    assert abs(value) < 1000 if raw == 128 else abs(value) > 30000
                    count += 1
        assert not check(consumer), 'Consumer-only reports must not replace gamepad state'
        assert not check(bytes([0x55]) + neutral[1:]), 'Undeclared report ID must be ignored'
        for length in range(1,11):
            assert not check(neutral[:length]), (name, 'truncated', length)
        print(name.decode(), 'OK: buttons/release, Guide, triggers, hats, sticks, truncated/Consumer reports')
    size = ctypes.c_uint16(99)
    assert not known(b'Other controller', ctypes.byref(size)) and size.value == 0
    # Report without IDs remains supported for existing USB/generic devices.
    no_id = bytes.fromhex('05 01 09 05 A1 01 09 30 15 00 26 FF 00 75 08 95 01 81 02 C0')
    assert parse(1, b'\x80', 1, no_id, len(no_id), ctypes.byref(gp), ctypes.byref(guide))
    assert abs(gp.lx) < 1000
    print(f'GameSir regression OK: {count} gamepad assertions plus invalid/Consumer packets and unnumbered HID')
