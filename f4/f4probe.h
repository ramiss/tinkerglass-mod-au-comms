/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Speed test packets, beside f4proto on the same bus command ('F' 'B' instead of 'F' '4'). The O4 sends them
 * (mods/link/src/speed.h); this is the goggles' part: memory only, a few instructions per packet.
 *   'F' 'B' 1 kind | step:u16 want:u16 | seq:u32 | sender's clock, us:u32 | filling
 *   ECHO    answered with its header, filled up to `want` bytes
 *   FLOOD   sent without wanting an answer: only counted. A new step number starts a new count
 *   REPORT  answered with the header and: packets, bytes, us from first to last, average and worst lateness in us
 *           (lateness: against the fastest packet of the step, so the two clocks need not agree) */
#ifndef F4PROBE_H
#define F4PROBE_H
#include <stdint.h>
#include <string.h>

enum { F4B_ECHO = 1, F4B_FLOOD, F4B_REPORT };
#define F4B_HDR 16
#define F4B_MAX 1000
typedef struct { uint16_t step; uint32_t n, bytes, first, last, base; int32_t min, max; int64_t sum; } f4probe;

static inline void f4b_w32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> 8 * i); }
static inline uint32_t f4b_r32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static inline void f4b_head(uint8_t *p, int kind, unsigned step, unsigned want, uint32_t seq, uint32_t us) {
    p[0] = 'F'; p[1] = 'B'; p[2] = 1; p[3] = (uint8_t)kind; f4b_w32(p + 4, step | want << 16); f4b_w32(p + 8, seq); f4b_w32(p + 12, us);
}
static inline int f4b_is(const uint8_t *d, int len) { return len >= F4B_HDR && d[0] == 'F' && d[1] == 'B' && d[2] == 1; }
/* The answer's length, 0 for none. out must hold F4B_MAX. */
static inline int f4probe_input(f4probe *s, const uint8_t *d, int len, uint32_t us, uint8_t *out) {
    uint32_t w = f4b_r32(d + 4); uint16_t step = (uint16_t)w; unsigned want = w >> 16;
    if (d[3] == F4B_ECHO) { if (want < F4B_HDR) want = F4B_HDR; if (want > F4B_MAX) want = F4B_MAX; memset(out, 0x55, want); memcpy(out, d, F4B_HDR); return (int)want; }
    if (step != s->step) { memset(s, 0, sizeof *s); s->step = step; }
    if (d[3] == F4B_FLOOD) {
        uint32_t off = us - f4b_r32(d + 12); if (!s->n) { s->first = us; s->base = off; }
        int32_t o = (int32_t)(off - s->base); if (o < s->min) s->min = o; if (o > s->max) s->max = o;
        s->sum += o; s->n++; s->bytes += (uint32_t)len; s->last = us; return 0;
    }
    if (d[3] != F4B_REPORT) return 0;
    memcpy(out, d, F4B_HDR); f4b_w32(out + 16, s->n); f4b_w32(out + 20, s->bytes); f4b_w32(out + 24, s->last - s->first);
    f4b_w32(out + 28, s->n ? (uint32_t)(s->sum / (int64_t)s->n - s->min) : 0); f4b_w32(out + 32, (uint32_t)(s->max - s->min)); return 36;
}
#endif
