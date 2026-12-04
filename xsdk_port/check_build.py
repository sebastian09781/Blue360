#!/usr/bin/env python3
"""Independently decode and check the produced XEX2, exports and page digests."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess


def check(data, def_path, nm_path, elf_path):
    def u32(buf, offset):
        return struct.unpack_from('>I', buf, offset)[0]

    assert data[:4] == b'XEX2', 'not XEX2'
    assert u32(data, 4) == 0xa, 'not a system DLL with exports to titles'
    header_size, security, count = u32(data, 8), u32(data, 16), u32(data, 20)
    size = u32(data, security + 4)
    base = u32(data, security + 0x110)
    assert 0x90000000 <= base < base + size <= 0xa0000000
    options = dict(struct.unpack_from('>II', data, 24 + i * 8) for i in range(count))
    assert options[0x10201] == base
    fmt = options[0x3ff]
    fmt_size = u32(data, fmt)
    assert struct.unpack_from('>HH', data, fmt + 4) == (0, 1), 'expected unencrypted basic compression'
    assert fmt_size >= 8 and (fmt_size - 8) % 8 == 0
    image = bytearray()
    cursor = header_size
    for offset in range(fmt + 8, fmt + fmt_size, 8):
        initialized, zeros = struct.unpack_from('>II', data, offset)
        assert cursor + initialized <= len(data)
        image += data[cursor:cursor + initialized]
        image += bytes(zeros)
        cursor += initialized
    assert cursor == len(data) and len(image) <= size
    image += bytes(size - len(image))
    assert image[:4] == b'MZ\x90\0'
    pe = struct.unpack_from('<I', image, 0x3c)[0]
    assert image[pe:pe + 4] == b'PE\0\0'
    machine, sections = struct.unpack_from('<HH', image, pe + 4)
    assert machine == 0x1f2
    optional_size = struct.unpack_from('<H', image, pe + 20)[0]
    executable_ranges = []
    for i in range(sections):
        offset = pe + 24 + optional_size + 40 * i
        virtual_size, rva = struct.unpack_from('<II', image, offset + 8)
        flags = struct.unpack_from('<I', image, offset + 36)[0]
        if flags & 0x20000000:
            executable_ranges.append((base + rva, base + rva + virtual_size))
    assert any(start <= options[0x10100] < end for start, end in executable_ranges)
    table = u32(data, security + 0x160) - base
    assert 0 <= table < len(image) - 0x2c
    assert struct.unpack_from('>3I', image, table) == (0x48000000, 0x00485645, 0x48000000)
    export_base, export_count, ordinal_base = struct.unpack_from('>III', image, table + 0x20)
    assert export_count == 24 and ordinal_base == 1
    actual = {i + 1: (export_base << 16) + u32(image, table + 0x2c + 4 * i)
              for i in range(export_count)}
    symbols = {}
    for line in subprocess.check_output([nm_path, '--defined-only', str(elf_path)], text=True).splitlines():
        fields = line.split()
        if len(fields) == 3:
            symbols[fields[2]] = int(fields[0], 16)
    expected = re.findall(r'^\s*(\w+)\s+@(\d+)\s*$', def_path.read_text(), re.M)
    assert len(expected) == 24
    for name, ordinal in expected:
        address = actual[int(ordinal)]
        assert address == symbols[name], f'wrong symbol for ordinal {ordinal}'
        assert any(start <= address < end for start, end in executable_ranges)
    for marker in (b'BT360 System Plugin v%s iniciado', b'WORKER POLICY:', b'CLASSIC PAGE: solicitado timeout=0x2000 (5120 ms)', b'CLASSIC BOND:', b'CLASSIC MULTIPAD:', b'CLASSIC LINK:'):
        assert marker in image, f'missing log marker {marker!r}'
    descriptors = u32(data, security + 0x180)
    assert descriptors * 4096 == size
    expected_digest = data[security + 0x114:security + 0x128]
    for i in range(descriptors):
        offset = security + 0x184 + 24 * i
        descriptor = data[offset:offset + 24]
        assert u32(descriptor, 0) >> 4 == 1, 'expected one 4KB page per descriptor'
        digest = hashlib.sha1(image[i * 4096:(i + 1) * 4096] + descriptor).digest()
        assert digest == expected_digest, f'page {i} hash mismatch'
        expected_digest = descriptor[4:24]
    assert expected_digest == bytes(20)
    header_digest = hashlib.sha1(data[security + 0x17c:header_size] + data[:security + 8]).digest()
    assert data[security + 0x164:security + 0x178] == header_digest
    # Import records form an independent SHA-1 chain in the header.
    imports = options[0x103ff]
    imports_size, names_size, libraries = struct.unpack_from('>III', data, imports)
    offset = imports + 12 + names_size
    expected_digest = data[security + 0x12c:security + 0x140]
    for _ in range(libraries):
        record_size = u32(data, offset)
        record = data[offset:offset + record_size]
        assert hashlib.sha1(record[4:]).digest() == expected_digest
        expected_digest = record[4:24]
        offset += record_size
    assert expected_digest == bytes(20) and offset == imports + imports_size
    return dict(bytes=len(data), sha256=hashlib.sha256(data).hexdigest(),
                base=f'{base:08X}', image_bytes=size, checked_pages=descriptors,
                exports=24, import_libraries=libraries, markers=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('xex', type=Path)
    parser.add_argument('--def-file', type=Path, required=True)
    parser.add_argument('--nm', required=True)
    parser.add_argument('--elf', type=Path, required=True)
    parser.add_argument('--report', type=Path)
    args = parser.parse_args()
    result = check(args.xex.read_bytes(), args.def_file, args.nm, args.elf)
    report = json.dumps(result, indent=2)
    print(report)
    if args.report:
        args.report.write_text(report + '\n')
