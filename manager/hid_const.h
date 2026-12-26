#ifndef BLUE360_HID_CONST_H
#define BLUE360_HID_CONST_H

#include <stdint.h>
#include <string.h>

/* Classifies the bytes of input report `id` (index 0 = the ID byte when hasIds) from its HID descriptor:
 * out[k] = 1 constant (padding; cheap pads put their battery there), 2 data, 0 not described. */
static void HidConst_Map(const uint8_t* d, uint32_t n, uint8_t id, int hasIds, uint8_t* out, uint32_t cap) {
    uint32_t i = 0, bit = hasIds ? 8u : 0u, size = 0, count = 0, rid = 0, sp = 0, st[4][3];
    memset(out, 0, cap);
    while (i < n) {
        uint32_t tag = d[i] & 0xFCu, len = d[i] & 3u, v = 0, k;
        if (d[i] == 0xFEu) { /* long item: FE size tag data */
            i += 3u + ((i + 1u < n) ? d[i + 1u] : 0u);
            continue;
        }
        if (len == 3u) len = 4u;
        for (k = 0; k < len && i + 1u + k < n; k++) v |= (uint32_t)d[i + 1u + k] << (8u * k);
        i += 1u + len;
        if (tag == 0x74u) size = v;
        else if (tag == 0x94u) count = v;
        else if (tag == 0x84u) rid = v;
        else if (tag == 0xA4u && sp < 4u) { st[sp][0] = size; st[sp][1] = count; st[sp][2] = rid; sp++; }
        else if (tag == 0xB4u && sp > 0u) { sp--; size = st[sp][0]; count = st[sp][1]; rid = st[sp][2]; }
        else if (tag == 0x80u && (!hasIds || rid == id)) {
            uint32_t end = (size > cap * 8u || count > cap * 8u) ? cap * 8u : bit + size * count;
            for (; bit < end && bit < cap * 8u; bit++) {
                if ((v & 1u) == 0u) out[bit / 8u] = 2u;
                else if (out[bit / 8u] == 0u) out[bit / 8u] = 1u;
            }
        }
    }
}

#endif /* BLUE360_HID_CONST_H */
