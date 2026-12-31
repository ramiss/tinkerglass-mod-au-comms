/* SPDX-License-Identifier: AGPL-3.0-or-later
 * f4proto over a link where only one side can ask and the other can only answer. The O4 asks; the
 * goggles put their own datagrams into the answer. So one working direction of DJI's routing is enough.
 *
 * Request:  one f4proto datagram, or nothing (a poll).
 * Answer:   'F' '4', then datagrams as {length:u16, bytes}, as many as fit. */
#ifndef F4PEER_H
#define F4PEER_H
#include "f4proto.h"

#define F4PEER_ANSWER 460        /* biggest answer */
typedef struct f4peer f4peer;
/* The answering side. Callbacks run inside f4peer_answer, on its thread, and may call f4peer_send. */
f4peer *f4peer_new(const f4p_config *cfg);                       /* cfg->send is ignored */
void f4peer_free(f4peer *);
int f4peer_answer(f4peer *, const uint8_t *req, int len, uint8_t *out, int cap, int64_t now_ms);   /* length of the answer */
uint32_t f4peer_send(f4peer *, int channel, const uint8_t *msg, int len, int64_t now_ms);
uint32_t f4peer_send_urgent(f4peer *, int channel, const uint8_t *msg, int len, int64_t now_ms);
void f4peer_limit(f4peer *, int bytes_per_s, int dgram, int urgent_only);
f4p_stats f4peer_stats(f4peer *);
/* The asking side: calls input() for each datagram of an answer. 0, or -1 when it is not an answer of ours. */
int f4peer_split(const uint8_t *ans, int len, void (*input)(void *user, const uint8_t *d, int n), void *user);
#endif
