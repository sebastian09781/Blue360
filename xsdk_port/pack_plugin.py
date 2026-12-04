#!/usr/bin/env python3
"""Use xSDK's packer and add BT360's native ordinal export table.

Layout and resolution are documented in the public sources:
https://github.com/xenia-project/xenia/blob/master/src/xenia/kernel/util/xex2_info.h
https://github.com/xenia-project/xenia/blob/master/src/xenia/cpu/xex_module.cc
https://github.com/emoose/xbox-reversing/blob/master/xbox360.py
The upstream packer generates page/import digests after our table is inserted.
"""
import argparse
import importlib.util
from pathlib import Path
import re
import struct
import subprocess
import sys

EXPORT_OFFSET = 0x800  # Unused part of the reserved, read-only PE header page.
EXPORT_MAGIC = (0x48000000, 0x00485645, 0x48000000)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--xsdk', type=Path, required=True)
    parser.add_argument('--base', type=lambda s: int(s, 0), required=True)
    parser.add_argument('--def-file', type=Path, required=True)
    parser.add_argument('--nm', required=True)
    parser.add_argument('elf', type=Path)
    parser.add_argument('xex', type=Path)
    args = parser.parse_args()
    symbols = {}
    for line in subprocess.check_output([args.nm, '--defined-only', str(args.elf)], text=True).splitlines():
        fields = line.split()
        if len(fields) == 3:
            symbols[fields[2]] = int(fields[0], 16)
    exports = [(int(ordinal), name) for name, ordinal in re.findall(
        r'^\s*(\w+)\s+@(\d+)\s*$', args.def_file.read_text(), re.M)]
    exports.sort()
    if [ordinal for ordinal, _ in exports] != list(range(1, 25)):
        raise SystemExit('BT360 must export exactly ordinals 1..24')
    functions = [symbols[name] for _, name in exports]
    spec = importlib.util.spec_from_file_location('xsdk_elf2xex', args.xsdk / 'tools/elf2xex.py')
    packer = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(packer)
    _, sections = packer.read_elf(args.elf.read_bytes())
    for address in functions:
        if not any(s['flags'] & packer.SHF_EXECINSTR and
                   s['address'] <= address < s['address'] + s['size'] for s in sections):
            raise SystemExit(f'export does not point to executable code: {address:#x}')
    image_base = args.base & 0xffff0000
    table = struct.pack('>11I', *EXPORT_MAGIC, 0, 0, 0, 0, 0, image_base >> 16, len(exports), 1)
    table += struct.pack('>24I', *(address - image_base for address in functions))
    original_build_image = packer.build_image
    original_pe_headers = packer.pe_headers
    original_build_xex = packer.build_xex

    def build_image(*params):
        image, runs = original_build_image(*params)
        assert EXPORT_OFFSET + len(table) <= packer.PE_HEADER_BYTES
        image[EXPORT_OFFSET:EXPORT_OFFSET + len(table)] = table
        return image, runs

    def pe_headers(*params):
        end = original_pe_headers(*params)
        assert end <= EXPORT_OFFSET, 'PE headers overlap the export table'
        return end

    def build_xex(*params):
        result = bytearray(original_build_xex(*params))
        security_offset = struct.unpack_from('>I', result, 0x10)[0]
        struct.pack_into('>I', result, security_offset + 0x160, args.base + EXPORT_OFFSET)
        # Same header digest rule as the upstream packer.
        header_size = struct.unpack_from('>I', result, 8)[0]
        digest = packer.sha1(result[security_offset + 0x17c:header_size], result[:security_offset + 8])
        result[security_offset + 0x164:security_offset + 0x178] = digest
        return bytes(result)

    packer.build_image = build_image
    packer.pe_headers = pe_headers
    packer.build_xex = build_xex
    sys.argv = ['elf2xex.py', '--dll', hex(args.base), str(args.elf), str(args.xex)]
    packer.main()
    for ordinal, name in exports:
        print(f'Export @{ordinal:02d}: {name} -> {symbols[name]:08X}')


if __name__ == '__main__':
    main()
