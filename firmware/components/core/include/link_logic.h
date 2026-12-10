#ifndef LINK_LOGIC_H
#define LINK_LOGIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "protocol.h"
#include "ring.h"

/* control -> link: one SET_PROFILE outcome; points = accepted points, 0 for an abort */
typedef struct {
  uint16_t id;
  bool accepted;
  uint8_t points;
} profile_result_t;

/* last accepted command IDs, kept in RTC memory; has_* false = none yet, so the next ID counts as new */
typedef struct {
  uint16_t last_profile_id;
  bool has_profile_id;
  uint8_t last_reset_id;
  bool has_reset_id;
} command_ids_t;

/* largest rocket -> ground frame is STATS */
enum { DOWN_FRAME_MAX = 17 };

/* encoded downlink frame, the element of the frame queue */
typedef struct {
  uint8_t len;
  uint8_t bytes[DOWN_FRAME_MAX];
} down_frame_t;

/* caller owns the storage; fields are private to link_logic.c */
typedef struct link_logic {
  command_ids_t* ids;
  bool has_pending;
  down_frame_t pending;
} link_logic_t;

/* false = not a downlink frame that fits DOWN_FRAME_MAX */
bool down_frame_encode(const frame_t* f, down_frame_t* out);

/* ids is updated in place on every new accepted command */
void link_logic_init(link_logic_t* l, command_ids_t* ids);
/* one received datagram; queues commands on cmd_q (frame_t) and returns frames to send via out[] */
size_t link_logic_on_rx(link_logic_t* l, const uint8_t* buf, size_t len, ring_t* cmd_q, frame_t* out, size_t out_cap);
/* records the ID when accepted and new, then returns the PROFILE_ACK */
size_t link_logic_on_result(link_logic_t* l, const profile_result_t* r, frame_t* out, size_t out_cap);
/* frame_q holds down_frame_t; sends oldest first, stops when link_send fails and keeps that frame */
void link_logic_pump_tx(link_logic_t* l, ring_t* frame_q);

#endif
