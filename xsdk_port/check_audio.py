#!/usr/bin/env python3
"""Compare the actual integer audio helpers with the original soft limiter."""
import ctypes
from pathlib import Path
import random
import struct
import subprocess
import tempfile


with tempfile.TemporaryDirectory(prefix='bt360-audio-') as folder:
    folder = Path(folder)
    source = folder / 'wrapper.c'
    library = folder / 'wrapper.so'
    source.write_text('#include "audio_fixed.h"\n'
                      'int32_t sample(uint32_t bits) { return bt_audio_sample_q20(bits); }\n'
                      'int16_t pcm(int32_t q20) { return bt_audio_q20_pcm16(q20); }\n')
    subprocess.run(['cc', '-shared', '-fPIC', '-O2', '-Wall', '-Wextra', '-Werror',
                    '-I', str(Path(__file__).resolve().parent), str(source), '-o', str(library)], check=True)
    helpers = ctypes.CDLL(str(library))
    helpers.sample.argtypes = [ctypes.c_uint32]
    helpers.sample.restype = ctypes.c_int32
    helpers.pcm.argtypes = [ctypes.c_int32]
    helpers.pcm.restype = ctypes.c_int16
    for bits, expected in [(0, 0), (0x80000000, 0), (1, 0), (0x3f800000, 1 << 20),
                           (0xbf800000, -(1 << 20)), (0x7f800000, 0),
                           (0xff800000, 0), (0x7fc00000, 0)]:
        assert helpers.sample(bits) == expected, hex(bits)
    rng = random.Random(360)
    max_error = 0
    # Include the knee, silence, full scale and large downmix values.
    values = [0, .85, -.85, 1, -1, 8, -8, .000001, -.000001]
    values += [rng.uniform(-8, 8) for _ in range(20000)]
    for value in values:
        bits = struct.unpack('>I', struct.pack('>f', value))[0]
        value = struct.unpack('>f', struct.pack('>I', bits))[0]
        actual = helpers.pcm(helpers.sample(bits))
        magnitude = abs(value)
        if magnitude > .85:
            over = magnitude - .85
            magnitude = .85 + .15 * over / (.15 + over)
        expected = int(magnitude * 32767 + .5) * (-1 if value < 0 else 1)
        max_error = max(max_error, abs(actual - expected))
        assert abs(actual - expected) <= 1, (value, actual, expected)
    # The downmix includes six inputs clamped to +/-8, so its theoretical
    # bound is below 24 in Q20. The limiter must stay monotonic and in int16.
    previous = -32768
    for sample in range(-24 * (1 << 20), 24 * (1 << 20), 8191):
        actual = helpers.pcm(sample)
        assert previous <= actual <= 32767
        previous = actual
    print(f'Audio OK: {len(values)} samples vs reference, max error {max_error} PCM unit; boundary/monotonicity checks passed')
