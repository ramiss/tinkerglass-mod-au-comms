/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Live packets on the radio, beside f4proto on the same bus command ('F' 'L' instead of 'F' '4'). No I/O and no clock of its own.
 *   DATA    O4 to goggles, wants no answer:
 *           'F' 'L' 1 1 | topic:u8 known:u8 seq:u16 | mod:u32 | time:u32 | uncertain:u16 0:u16 | data
 *           time: when it was measured, in us of the goggles' clock (its lowest 32 bits); known 0 = clocks not matched yet;
 *           uncertain: by how much that may be wrong, in 10 us
 *   CLOCK   a question: 'F' 'L' 1 2 | number:u32      the answer: the same, the goggles' clock, us:u64, and what the O4's chip clock
 *           shows at that moment, us:u64, 0 = not known
 *   RACE    goggles to O4, the only thing they say unasked, and only right after the user switched it on while Race Mode keeps the
 *           O4 silent: 'F' 'L' 1 3 | 1:u8 = messages are allowed in Race Mode. Wants no answer
 * The clocks: DJI's radio keeps the O4's chip clock on the goggles (/proc/driver/timesync there), good to some hundredths of a ms. So
 * the goggles can name one moment on both clocks, and it does not matter how long the answer takes. It counts only if it lies
 * between question and answer. Without it: the answer was written somewhere between question and answer, most likely in the
 * middle; the quickest of the last answers counts, and half of its round trip remains as uncertainty. */
#ifndef F4LIVE_H
#define F4LIVE_H
#include "f4link.h"
#include <time.h>
enum { F4V_DATA = 1, F4V_CLOCK, F4V_RACE };
#define F4V_RACE_LEN 5
#define F4V_HDR 20
#define F4V_ASK 8
#define F4V_ANSWER 24
#define F4V_EXACT 100          /* us: what we say about a clock from the radio; its own jitter was 35 */
#define F4V_KEEP 16
static inline int f4v_is(const uint8_t *d, int n) { return n >= F4V_ASK && d[0] == 'F' && d[1] == 'L' && d[2] == 1; }

static inline void f4v_race(uint8_t b[F4V_RACE_LEN], int on) { b[0] = 'F'; b[1] = 'L'; b[2] = 1; b[3] = F4V_RACE; b[4] = on != 0; }
/* what it says: 0 or 1; -1 = it is something else */
static inline int f4v_race_on(const uint8_t *d, int n) { return n == F4V_RACE_LEN && d[0] == 'F' && d[1] == 'L' && d[2] == 1 && d[3] == F4V_RACE && d[4] < 2 ? d[4] : -1; }

static inline int64_t f4_boot_us(void) { struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return t.tv_sec * 1000000LL + t.tv_nsec / 1000; }
/* the chip's own counter, which DJI's times are in */
static inline int64_t f4_chip_us(void) {
#ifdef __aarch64__
    uint64_t v, f; __asm__ volatile("isb; mrs %0, cntvct_el0; mrs %1, cntfrq_el0" : "=r"(v), "=r"(f)); return (int64_t)(v / f * 1000000 + v % f * 1000000 / f);
#else
    return f4_boot_us();
#endif
}

/* the O4's side */
typedef struct { int64_t exact; int has, odd;      /* odd: the radio's clock did not fit between question and answer */
    struct { int64_t off; uint32_t rtt; } k[F4V_KEEP]; unsigned n; } f4v_clock;
static inline void f4v_ask(uint8_t *b, uint32_t num) { b[0] = 'F'; b[1] = 'L'; b[2] = 1; b[3] = F4V_CLOCK; memcpy(b + 4, &num, 4); }
/* asked at t0, answered at t1; own: our chip clock minus CLOCK_BOOTTIME. 0 = it was the answer */
static inline int f4v_heard(f4v_clock *c, uint32_t num, int64_t t0, int64_t t1, int64_t own, const uint8_t *a, int n) {
    uint32_t k; int64_t t, x = 0; if (n < 16 || !f4v_is(a, n) || a[3] != F4V_CLOCK) return -1;
    memcpy(&k, a + 4, 4); memcpy(&t, a + 8, 8); if (k != num || t1 < t0) return -1;
    int i = (int)(c->n++ % F4V_KEEP); c->k[i].off = t - (t0 + t1) / 2; c->k[i].rtt = (uint32_t)(t1 - t0);
    if (n >= F4V_ANSWER) memcpy(&x, a + 16, 8);
    c->has = x && x - own >= t0 - 300 && x - own <= t1 + 300; if (c->has) c->exact = t - (x - own); else if (x) c->odd++;
    return 0;
}
static inline int f4v_offset(const f4v_clock *c, int64_t *off, uint32_t *uncertain) {      /* 1 = known */
    int m = c->n < F4V_KEEP ? (int)c->n : F4V_KEEP, b = 0; if (!m) return 0;
    if (c->has) { *off = c->exact; *uncertain = F4V_EXACT; return 1; }
    for (int i = 1; i < m; i++) if (c->k[i].rtt < c->k[b].rtt) b = i;
    *off = c->k[b].off; *uncertain = c->k[b].rtt / 2; return 1;
}
static inline int f4v_data(uint8_t *b, int topic, uint16_t seq, uint32_t mod, const f4v_clock *c, int64_t t, const void *d, int n) {
    int64_t off = 0; uint32_t un = 0; int known = f4v_offset(c, &off, &un); uint32_t w = known ? (uint32_t)(t + off) : 0; un /= 10; uint16_t u = un > 65535 ? 65535 : (uint16_t)un;
    memset(b, 0, F4V_HDR); b[0] = 'F'; b[1] = 'L'; b[2] = 1; b[3] = F4V_DATA; b[4] = (uint8_t)topic; b[5] = (uint8_t)known; memcpy(b + 6, &seq, 2); memcpy(b + 8, &mod, 4); memcpy(b + 12, &w, 4); memcpy(b + 16, &u, 2); memcpy(b + F4V_HDR, d, (size_t)n); return F4V_HDR + n;
}

/* the goggles' side: one of these for every mod that sends */
typedef struct { uint32_t mod, seq, lost, now, before; float avg; int64_t turn, last; } f4v_seen;
/* fills h; now: the goggles' clock, us */
static inline void f4v_take(f4v_seen *s, const uint8_t *d, int64_t now, f4live *h) {
    uint32_t w; uint16_t q, u; memcpy(&q, d + 6, 2); memcpy(&w, d + 12, 4); memcpy(&u, d + 16, 2);
    if (!s->last || now - s->last > 5000000) { uint32_t m = s->mod; memset(s, 0, sizeof *s); s->mod = m; s->seq = q; }      /* a new stream */
    uint16_t step = (uint16_t)(q - (uint16_t)s->seq); int newer = step < 0x8000; if (newer) { if (step > 1) s->lost += step - 1u; s->seq += step; } else if (s->lost) s->lost--;      /* it came after a younger one */
    s->last = now; memset(h, 0, sizeof *h); h->seq = newer ? s->seq : s->seq - (uint16_t)(0u - step); h->lost = s->lost; if (!d[5]) return;
    int32_t ago = (int32_t)((uint32_t)now - w); h->t_us = now - ago; uint32_t took = ago < 0 ? 0 : (uint32_t)ago; h->took_us = took; h->clock_us = u * 10u;
    if (now - s->turn >= 2000000) { s->before = now - s->turn < 4000000 ? s->now : 0; s->now = 0; s->turn = now; }
    if (took > s->now) s->now = took;
    s->avg = s->avg > 0 ? s->avg + ((float)took - s->avg) / 64 : (float)took; h->typical_us = (uint32_t)s->avg; h->worst_us = s->now > s->before ? s->now : s->before;
}
#endif
