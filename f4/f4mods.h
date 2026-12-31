/* SPDX-License-Identifier: AGPL-3.0-or-later
 * What both ends of the link know about the mods that use it: names, how much each may have waiting, which ones the
 * user switched off, and who has room. The channels of the radio messages (f4proto):
 *   F4CH_MOD    mod:u32 (f4link_hash of the name), topic:u8, data: everything that mods send
 *   F4CH_MODS   goggles to O4   off=<name>,<name>;top=<name>,<name>     every few seconds and at once after a change
 *               O4 to goggles   <room>;<name>:<bytes per second>:<needed>:<F4M_...>;...     the answer
 * The others are the link's own. */
#ifndef F4MODS_H
#define F4MODS_H
#include "f4link.h"
#include <strings.h>
enum { F4CH_ECHO = 2, F4CH_LINK = 4, F4CH_SPEED = 5, F4CH_MODS = 6, F4CH_MOD = 16 };
#define F4M_PRE 5               /* mod and topic in front of the data */
#define F4M_CLIENTS 64          /* connections at each end */
#define F4M_LISTEN 8            /* other mods one connection may listen to */
#define F4M_WAIT 4              /* messages one connection may have waiting: the queue is for all */
#define F4M_WAIT_BYTES 32768    /* and bytes */
#define F4M_NAME 25
#define F4M_LIST 1700           /* a list of 64 names */
#define F4M_SMALL 500           /* bytes per second for a mod that named no need */
/* 1 = a proper name; copied to o. Lists are made with , : ; = and tabs, so a name has none. "link" and "echo" are ours */
static inline int f4m_name(char o[F4M_NAME], const char *s, int n) {
    if (n < 1 || n >= F4M_NAME || (n == 4 && (!memcmp(s, "link", 4) || !memcmp(s, "echo", 4)))) return 0;
    for (int i = 0; i < n; i++) if (!((s[i] | 32) >= 'a' && (s[i] | 32) <= 'z') && !(s[i] >= '0' && s[i] <= '9') && (!s[i] || !strchr("._- ", s[i]))) return 0;
    memcpy(o, s, (size_t)n); o[n] = 0; return 1;
}
/* the place of name in the list a,b,c, from 0; -1 = not in it */
static inline int f4m_at(const char *list, const char *name) {
    size_t l = strlen(name); int i = 0; for (const char *p = list; l && *p; i++) { size_t k = strcspn(p, ","); if (k == l && !memcmp(p, name, l)) return i; p += k + (p[k] == ','); } return -1;
}
static inline int f4m_in(const char *list, const char *name) { return f4m_at(list, name) >= 0; }

/* Who has room. The user's order counts: first the mods of the list, then the others by name. Each that still fits into
 * what the ones before it left gets its place; one that does not is passed over, so that the rest is not wasted. */
enum { F4M_RUNS, F4M_WAITS, F4M_TOO_BIG, F4M_OFF };        /* WAITS: the ones before it need the room; TOO_BIG: more than the whole limit */
typedef struct { const char *name; int need, off, state, left, tag; } f4m_place;        /* in: name, need, off, tag (the caller's); out: state, left (bytes per second before it) */
static inline void f4m_rank(f4m_place *p, int n, const char *top, int room) {
    for (int i = 1; i < n; i++) {
        f4m_place x = p[i]; int a = f4m_at(top, x.name), k = i; if (a < 0) a = 1 << 20;
        for (; k > 0; k--) { int b = f4m_at(top, p[k - 1].name); if (b < 0) b = 1 << 20; if (b < a || (b == a && strcasecmp(p[k - 1].name, x.name) <= 0)) break; p[k] = p[k - 1]; }
        p[k] = x;
    }
    for (int i = 0, left = room; i < n; i++) { p[i].left = left; p[i].state = p[i].off ? F4M_OFF : p[i].need <= left ? F4M_RUNS : p[i].need > room ? F4M_TOO_BIG : F4M_WAITS; if (p[i].state == F4M_RUNS) left -= p[i].need; }
}
#endif
