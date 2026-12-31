/* SPDX-License-Identifier: AGPL-3.0-or-later
 * f4proto: reliable messages of up to 32 KiB over a lossy link of small datagrams. The same code runs
 * on the O4 and on the goggles. No I/O and no clock of its own: the owner passes both in.
 *
 * Datagram: 'F' '4' version type | channel flags msg:u16 | frag:u16 frags:u16 | session:u32 | crc32 | data
 * Every fragment is acknowledged on its own; the sender keeps to a byte rate so that DJI's control
 * messages always have room. Urgent messages have a queue of their own and go first. */
#ifndef F4PROTO_H
#define F4PROTO_H
#include <stdint.h>

#define F4P_VERSION 1
#define F4P_HDR 20
#define F4P_MAX_MSG 32768
#define F4P_MAX_DGRAM 1000
#define F4P_QUEUE 64           /* messages waiting, for each of the two queues */

enum { F4P_HELLO = 1, F4P_DATA, F4P_ACK };

typedef struct f4p f4p;
typedef struct {
    int  (*send)(void *user, const uint8_t *dgram, int len);               /* 0 = handed over */
    void (*deliver)(void *user, int channel, const uint8_t *msg, int len); /* one whole message */
    void (*result)(void *user, uint32_t id, int ok);                       /* a queued message arrived, or gave up */
    void *user;
    void *send_user;    /* for send(), when it needs another one than `user` */
    int dgram;          /* biggest datagram, header included (default 220) */
    int bytes_per_s;    /* default 4000 */
    int rto_ms, tries;  /* default 300, 10 */
    uint32_t session;   /* random, not 0 */
} f4p_config;

typedef struct { uint32_t tx, rx, retx, bad, dup, delivered, sent, failed; int peer; int64_t last_rx_ms; int rtt_ms; } f4p_stats;

f4p *f4p_new(const f4p_config *cfg);
void f4p_free(f4p *);
/* Queue a message; returns its id (> 0), or 0 when the queue is full or it is too long. */
uint32_t f4p_send(f4p *, int channel, const uint8_t *msg, int len, int64_t now_ms);
uint32_t f4p_send_urgent(f4p *, int channel, const uint8_t *msg, int len, int64_t now_ms);
/* From now on: bytes per second, biggest datagram of new messages, and whether other than urgent messages wait. */
void f4p_limit(f4p *, int bytes_per_s, int dgram, int urgent_only);
void f4p_input(f4p *, const uint8_t *dgram, int len, int64_t now_ms);
/* Call at least every 50 ms. */
void f4p_tick(f4p *, int64_t now_ms);
const f4p_stats *f4p_get_stats(const f4p *);
#endif
