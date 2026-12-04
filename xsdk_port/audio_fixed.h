#ifndef BT360_AUDIO_FIXED_H
#define BT360_AUDIO_FIXED_H
#include <stdint.h>

/* Interpret the kernel's IEEE binary32 sample as integer bits. No float ABI
 * or FPU registers are used on the plugin/system thread. Q20 has enough
 * precision for 16-bit PCM, with headroom for a six-channel downmix. */
static inline int32_t bt_audio_sample_q20(uint32_t bits) {
    unsigned exponent = (bits >> 23) & 255u;
    unsigned shift;
    uint32_t magnitude;
    if (exponent == 0u || exponent == 255u) return 0; /* silence/denormal/NaN/Inf */
    if (exponent >= 130u) magnitude = 8u << 20;
    else {
        shift = 130u - exponent;
        magnitude = shift >= 32u ? 0u : ((bits & 0x7fffffu) | 0x800000u) >> shift;
    }
    return (bits & 0x80000000u) ? -(int32_t)magnitude : (int32_t)magnitude;
}

static inline int16_t bt_audio_q20_pcm16(int32_t sample) {
    const int32_t knee = 891290; /* round(0.85 * 2^20) */
    const int32_t span = 157286; /* 2^20 - knee */
    int32_t magnitude = sample < 0 ? -sample : sample;
    int32_t pcm;
    if (magnitude > knee) {
        int32_t over = magnitude - knee;
        magnitude = knee + (int32_t)(((int64_t)span * over) / (span + over));
    }
    pcm = (int32_t)(((int64_t)magnitude * 32767 + (1 << 19)) >> 20);
    if (pcm > 32767) pcm = 32767;
    return (int16_t)(sample < 0 ? -pcm : pcm);
}

static inline int bt_audio_sample_diag(uint32_t bits) {
    return (int)(((int64_t)bt_audio_sample_q20(bits) * 10000) / (1 << 20));
}
#endif
