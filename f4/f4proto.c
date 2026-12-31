/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "f4proto.h"
#include <stdlib.h>
#include <string.h>

#define MAX_FRAGS 1024
#define WINDOW 12
#define SLOTS 4
#define DONE 32

typedef struct { int64_t *sent; uint8_t *tries, *got, *data; int len, part, frags, acked; uint8_t ch; uint16_t msg; uint32_t id; } outmsg;      /* one block of memory, beginning at sent */
typedef struct { uint8_t *data; int frags, have, len, fsize; uint8_t ch; uint16_t msg; int64_t last; uint8_t got[MAX_FRAGS]; } inmsg;
typedef struct { outmsg q[F4P_QUEUE]; int head, count; } lane;
struct f4p {
    f4p_config c; f4p_stats st; lane l[2]; int hold, big; uint16_t next_msg; uint32_t next_id;
    inmsg in[SLOTS]; uint32_t peer; uint16_t done[DONE]; unsigned ndone; double tokens; int64_t refill, hello;
};

static uint32_t crc32(uint32_t c, const uint8_t *p, int n) { c = ~c; while (n-- > 0) { c ^= *p++; for (int k = 0; k < 8; k++) c = c & 1 ? (c >> 1) ^ 0xEDB88320u : c >> 1; } return ~c; }
static void w16(uint8_t *p, unsigned v) { p[0] = v; p[1] = v >> 8; }
static void w32(uint8_t *p, uint32_t v) { w16(p, v); w16(p + 2, v >> 16); }
static unsigned r16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t r32(const uint8_t *p) { return r16(p) | (uint32_t)r16(p + 2) << 16; }

f4p *f4p_new(const f4p_config *cfg) {
    if (!cfg->send || !cfg->deliver || !cfg->session) return NULL;
    f4p *p = calloc(1, sizeof *p); if (!p) return NULL;
    p->c = *cfg;
    if (!p->c.send_user) p->c.send_user = p->c.user;
    if (p->c.dgram <= F4P_HDR + 16) p->c.dgram = 220;
    if (p->c.dgram > F4P_MAX_DGRAM) p->c.dgram = F4P_MAX_DGRAM;
    if (p->c.bytes_per_s <= 0) p->c.bytes_per_s = 4000;
    if (p->c.rto_ms <= 0) p->c.rto_ms = 300;
    if (p->c.tries <= 0 || p->c.tries > 200) p->c.tries = 10;
    p->big = p->c.dgram; p->tokens = p->c.dgram * 2; p->refill = p->hello = -1; p->st.rtt_ms = -1; p->next_msg = (uint16_t)cfg->session;
    return p;
}
static void drop_in(inmsg *m) { free(m->data); memset(m, 0, sizeof *m); }
void f4p_free(f4p *p) {
    if (!p) return;
    for (int k = 0; k < 2; k++) for (int i = 0; i < F4P_QUEUE; i++) free(p->l[k].q[i].sent);
    for (int i = 0; i < SLOTS; i++) free(p->in[i].data);
    free(p);
}
const f4p_stats *f4p_get_stats(const f4p *p) { return &p->st; }

static int emit(f4p *p, int type, int ch, unsigned msg, unsigned frag, unsigned frags, const uint8_t *d, int n) {
    uint8_t b[F4P_MAX_DGRAM] = { 'F', '4', F4P_VERSION, (uint8_t)type, (uint8_t)ch, 0 };
    w16(b + 6, msg); w16(b + 8, frag); w16(b + 10, frags); w32(b + 12, p->c.session);
    if (n) memcpy(b + F4P_HDR, d, n);
    w32(b + 16, crc32(crc32(0, b, 16), b + F4P_HDR, n));
    if (p->c.send(p->c.send_user, b, F4P_HDR + n)) return -1;
    p->tokens -= F4P_HDR + n; p->st.tx++; return 0;
}
void f4p_limit(f4p *p, int rate, int dgram, int urgent_only) {
    if (rate > 0) p->c.bytes_per_s = rate;
    if (dgram > F4P_HDR + 16) p->c.dgram = dgram > F4P_MAX_DGRAM ? F4P_MAX_DGRAM : dgram;
    if (p->c.dgram > p->big) p->big = p->c.dgram;      /* messages split earlier must still fit */
    p->hold = urgent_only;
}
static uint32_t put(f4p *p, lane *l, int ch, const uint8_t *msg, int len) {      /* l[0] urgent, l[1] the rest */
    int part = p->c.dgram - F4P_HDR;
    if (len < 0 || len > F4P_MAX_MSG || l->count == F4P_QUEUE || (len + part - 1) / part > MAX_FRAGS) return 0;
    outmsg *o = &l->q[(l->head + l->count) % F4P_QUEUE]; memset(o, 0, sizeof *o);
    size_t fr = len ? (len + part - 1) / part : 1;
    if (!(o->sent = calloc(1, fr * (sizeof *o->sent + 2) + len))) return 0;
    o->tries = (uint8_t *)(o->sent + fr); o->got = o->tries + fr; o->data = o->got + fr;
    if (len) memcpy(o->data, msg, len);
    o->len = len; o->ch = ch; o->part = part; o->frags = (int)fr; o->msg = p->next_msg++;
    if (!++p->next_id) ++p->next_id;
    o->id = p->next_id; l->count++; return o->id;
}
uint32_t f4p_send(f4p *p, int ch, const uint8_t *msg, int len, int64_t now) { (void)now; return put(p, &p->l[1], ch, msg, len); }
uint32_t f4p_send_urgent(f4p *p, int ch, const uint8_t *msg, int len, int64_t now) { (void)now; return put(p, &p->l[0], ch, msg, len); }
static void finish(f4p *p, lane *l, int ok) {
    outmsg *o = &l->q[l->head]; uint32_t id = o->id; free(o->sent); o->sent = NULL; l->head = (l->head + 1) % F4P_QUEUE; l->count--;
    if (ok) p->st.sent++; else p->st.failed++;
    if (p->c.result) p->c.result(p->c.user, id, ok);
}
/* what is due of a queue's first message; 0 = nothing more can go now */
static int work(f4p *p, lane *l, int64_t now) {
    outmsg *o = &l->q[l->head]; int part = o->part, fly = 0;
    for (int f = 0; f < o->frags && fly < WINDOW; f++) {
        if (o->got[f]) continue;
        fly++;
        if (o->tries[f] && now - o->sent[f] < p->c.rto_ms) continue;
        if (o->tries[f] >= p->c.tries) { finish(p, l, 0); return 1; }
        int n = o->len - f * part; if (n > part) n = part;
        if (p->tokens < F4P_HDR + n) return 0;
        if (o->tries[f]) p->st.retx++;
        if (emit(p, F4P_DATA, o->ch, o->msg, f, o->frags, o->data + f * part, n)) return 0;   /* the link is not up: try again later */
        o->tries[f]++; o->sent[f] = now;
    }
    return 1;
}
void f4p_tick(f4p *p, int64_t now) {
    if (p->refill < 0) p->refill = now;
    p->tokens += (double)(now - p->refill) * p->c.bytes_per_s / 1000; p->refill = now;
    double cap = p->c.bytes_per_s / 4.0 + p->big; if (p->tokens > cap) p->tokens = cap;
    for (int i = 0; i < SLOTS; i++) if (p->in[i].data && now - p->in[i].last > 30000) drop_in(&p->in[i]);
    p->st.peer = p->peer && now - p->st.last_rx_ms < 5000;
    if (p->hello < 0 || now - p->hello >= (p->st.peer ? 2000 : 1000)) { p->hello = now; emit(p, F4P_HELLO, 0, 0, 0, 0, NULL, 0); }
    for (int k = 0; k < 2 && !(k && p->hold); k++) if (p->l[k].count && !work(p, &p->l[k], now)) return;
}
static int was_done(f4p *p, uint16_t m) { for (int i = 0; i < DONE && i < (int)p->ndone; i++) if (p->done[i] == m) return 1; return 0; }
static void on_data(f4p *p, const uint8_t *d, int len, int64_t now) {
    int ch = d[4], n = len - F4P_HDR; unsigned msg = r16(d + 6), f = r16(d + 8), frags = r16(d + 10);
    if (!frags || frags > MAX_FRAGS || f >= frags || (!n && frags > 1)) { p->st.bad++; return; }
    if (was_done(p, msg)) { p->st.dup++; emit(p, F4P_ACK, ch, msg, f, frags, NULL, 0); return; }
    inmsg *m = NULL, *old = &p->in[0];
    for (int i = 0; i < SLOTS; i++) { if (p->in[i].data && p->in[i].msg == msg) m = &p->in[i]; if (!p->in[i].data || (old->data && p->in[i].last < old->last)) old = &p->in[i]; }
    if (!m) {
        m = old; drop_in(m);
        if (!(m->data = malloc(F4P_MAX_MSG))) return;
        m->frags = frags; m->msg = msg; m->ch = ch;
    }
    if (m->frags != (int)frags || m->ch != ch) { p->st.bad++; return; }
    m->last = now;
    if (!m->got[f]) {
        if (f + 1 < frags) { if (m->fsize && m->fsize != n) { p->st.bad++; return; } m->fsize = n; }
        else if (frags > 1 && !m->fsize) return;         /* the size of the others is not known yet: it is sent again */
        if ((int64_t)f * m->fsize + n > F4P_MAX_MSG || (m->fsize && n > m->fsize)) { p->st.bad++; return; }
        memcpy(m->data + (size_t)f * m->fsize, d + F4P_HDR, n); m->got[f] = 1; m->have++;
        if (f + 1 == frags) m->len = f * m->fsize + n;
    } else p->st.dup++;
    emit(p, F4P_ACK, ch, msg, f, frags, NULL, 0);
    if (m->have == m->frags) {
        p->done[p->ndone % DONE] = msg; p->ndone++;
        p->st.delivered++; p->c.deliver(p->c.user, ch, m->data, m->len); drop_in(m);
    }
}
void f4p_input(f4p *p, const uint8_t *d, int len, int64_t now) {
    if (len < F4P_HDR || len > F4P_MAX_DGRAM || d[0] != 'F' || d[1] != '4' || d[2] != F4P_VERSION || r32(d + 16) != crc32(crc32(0, d, 16), d + F4P_HDR, len - F4P_HDR)) { p->st.bad++; return; }
    uint32_t s = r32(d + 12);
    if (!s || s == p->c.session) return;                 /* our own datagram came back */
    if (s != p->peer) { p->peer = s; p->ndone = 0; for (int i = 0; i < SLOTS; i++) drop_in(&p->in[i]);
        /* a restarted peer lost the fragments it had acknowledged: send the whole message again */
        for (int k = 0; k < 2; k++) if (p->l[k].count) { outmsg *o = &p->l[k].q[p->l[k].head]; o->acked = 0; memset(o->got, 0, o->frags); memset(o->tries, 0, o->frags); } }
    p->st.rx++; p->st.last_rx_ms = now; p->st.peer = 1;
    if (d[3] == F4P_DATA) on_data(p, d, len, now);
    else if (d[3] == F4P_ACK) for (int k = 0; k < 2; k++) {
        lane *l = &p->l[k]; outmsg *o = &l->q[l->head]; unsigned f = r16(d + 8);
        if (!l->count || r16(d + 6) != o->msg || f >= (unsigned)o->frags || o->got[f]) continue;
        o->got[f] = 1; o->acked++;
        if (o->tries[f] == 1) p->st.rtt_ms = (int)(now - o->sent[f]);
        if (o->acked == o->frags) finish(p, l, 1);
        return;
    }
}
