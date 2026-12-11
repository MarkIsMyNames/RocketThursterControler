#include "link_logic.h"

#include <string.h>

#include "crc16.h"
#include "link.h"
#include "profile.h"
#include "safe_assert.h"

enum {
  ID16_BITS = 16,
  ID8_BITS = 8,
  NIBBLE_BITS = 4,
  BYTE_BITS = 8,
  CRC_BYTES = 2,
  ID_LOW_BYTE = 1,
  ID_HIGH_BYTE = 2,
  PROFILE_MIN_BYTES = 5,
  /* largest frame queue (Kconfig range) plus the pending frame and one empty pop */
  PUMP_TX_MAX = 1026
};

_Static_assert(DOWN_FRAME_MAX <= UINT8_MAX, "down_frame_t.len is one byte");

void link_logic_init(link_logic_t* l, command_ids_t* ids) {
  CHECK(l != NULL);
  CHECK(ids != NULL);
  (void)memset(l, 0, sizeof(*l));
  l->ids = ids;
}

bool down_frame_encode(const frame_t* f, down_frame_t* out) {
  CHECK((f != NULL) && (out != NULL));
  size_t len = 0U;
  const bool encoded = frame_encode(f, out->bytes, sizeof(out->bytes), &len) == PROTO_OK;
  CHECK(len <= DOWN_FRAME_MAX);
  if (encoded) {
    out->len = (uint8_t)len;
  }
  return encoded;
}

/* any 16-bit ID is valid; only an accepted ack carries points */
static frame_t profile_ack(uint16_t id, bool accepted, uint8_t points) {
  CHECK(points <= PROTO_MAX_POINTS);
  CHECK(accepted || (points == 0U));
  (void)id;
  const uint8_t field = (points == 0U) ? 0U : (uint8_t)(points - 1U);
  return (frame_t){.type = FRAME_PROFILE_ACK,
                   .body.profile_ack = {.id = id, .accepted = accepted, .points_minus_1 = field}};
}

static size_t on_reset(link_logic_t* l, const frame_t* f, ring_t* cmd_q, frame_t* out) {
  CHECK((l != NULL) && (f != NULL) && (cmd_q != NULL) && (out != NULL));
  CHECK((f->type == FRAME_RESET) && (l->ids != NULL));
  const uint8_t id = f->body.reset.id;
  bool acked = true;
  if (!l->ids->has_reset_id || id_is_newer(id, l->ids->last_reset_id, ID8_BITS)) {
    acked = ring_push(cmd_q, f) != RING_REJECTED;
    if (acked) {
      l->ids->last_reset_id = id;
      l->ids->has_reset_id = true;
    }
  }
  size_t replies = 0U;
  if (acked) {
    *out = (frame_t){.type = FRAME_RESET_ACK, .body.reset_ack.id = id};
    replies = 1U;
  }
  return replies;
}

static bool is_set_profile(const uint8_t* buf, size_t len) {
  CHECK(buf != NULL);
  CHECK(len <= PROTO_MAX_RX);
  bool profile = false;
  if ((len >= (size_t)PROFILE_MIN_BYTES) &&
      (((unsigned)buf[0] >> (unsigned)NIBBLE_BITS) == (unsigned)FRAME_SET_PROFILE)) {
    profile = true;
  }
  return profile;
}

static frame_t reject_by_id(const uint8_t* buf) {
  CHECK(buf != NULL);
  const uint16_t id = (uint16_t)((uint32_t)buf[ID_LOW_BYTE] | ((uint32_t)buf[ID_HIGH_BYTE] << (uint32_t)BYTE_BITS));
  const frame_t ack = profile_ack(id, false, 0U);
  CHECK(!ack.body.profile_ack.accepted);
  return ack;
}

/* over PROTO_MAX_FRAME the CRC can't be checked, so a SET_PROFILE header is enough to reject it by its ID */
static size_t on_long_profile(const uint8_t* buf, size_t len, frame_t* out) {
  CHECK((buf != NULL) && (out != NULL));
  CHECK((len > PROTO_MAX_FRAME) && (len <= PROTO_MAX_RX));
  const bool rejected = is_set_profile(buf, len);
  size_t replies = 0U;
  if (rejected) {
    *out = reject_by_id(buf);
    replies = 1U;
  }
  return replies;
}

/* the frame parsed up to its points, so reject it by the ID if the CRC holds */
static size_t on_bad_profile(const uint8_t* buf, size_t len, frame_t* out) {
  CHECK((buf != NULL) && (out != NULL));
  CHECK(len <= PROTO_MAX_FRAME);
  bool rejected = is_set_profile(buf, len);
  if (rejected) {
    const uint16_t sent_crc =
        (uint16_t)((uint32_t)buf[len - CRC_BYTES] | ((uint32_t)buf[len - 1U] << (uint32_t)BYTE_BITS));
    rejected = crc16_ccitt_false(buf, len - CRC_BYTES) == sent_crc;
  }
  size_t replies = 0U;
  if (rejected) {
    *out = reject_by_id(buf);
    replies = 1U;
  }
  return replies;
}

static size_t on_frame(link_logic_t* l, const frame_t* f, ring_t* cmd_q, frame_t* out) {
  CHECK((l != NULL) && (f != NULL));
  CHECK((cmd_q != NULL) && (out != NULL));
  size_t replies = 0U;
  switch (f->type) {
    case FRAME_RESET:
      replies = on_reset(l, f, cmd_q, out);
      break;
    case FRAME_SET_PROFILE:
      (void)ring_push(cmd_q, f);
      break;
    case FRAME_STATS:
    case FRAME_PROFILE_ACK:
    case FRAME_RESET_ACK:
    case FRAME_DIAG:
    default:
      replies = 0U;
      break;
  }
  return replies;
}

/* a frame within PROTO_MAX_FRAME: handled when it decodes, rejected by ID when only its points are bad */
static size_t on_short_frame(link_logic_t* l, const uint8_t* buf, size_t len, ring_t* cmd_q, frame_t* out) {
  CHECK((l != NULL) && (buf != NULL) && (cmd_q != NULL) && (out != NULL));
  CHECK(len <= PROTO_MAX_FRAME);
  frame_t f;
  const proto_status_t status = frame_decode(buf, len, &f);
  size_t replies = 0U;
  if (status == PROTO_OK) {
    replies = on_frame(l, &f, cmd_q, out);
  } else if ((status == PROTO_ERR_LENGTH) || (status == PROTO_ERR_RANGE)) {
    replies = on_bad_profile(buf, len, out);
  } else {
    replies = 0U;
  }
  return replies;
}

size_t link_logic_on_rx(link_logic_t* l, const uint8_t* buf, size_t len, ring_t* cmd_q, frame_t* out, size_t out_cap) {
  CHECK((l != NULL) && (buf != NULL) && (cmd_q != NULL) && (out != NULL));
  CHECK((out_cap >= 1U) && (len <= PROTO_MAX_RX));
  return (len > PROTO_MAX_FRAME) ? on_long_profile(buf, len, out) : on_short_frame(l, buf, len, cmd_q, out);
}

size_t link_logic_on_result(link_logic_t* l, const profile_result_t* r, frame_t* out, size_t out_cap) {
  CHECK((l != NULL) && (r != NULL) && (out != NULL));
  CHECK(out_cap >= 1U);
  CHECK(l->ids != NULL);
  if (r->accepted && (!l->ids->has_profile_id || id_is_newer(r->id, l->ids->last_profile_id, ID16_BITS))) {
    l->ids->last_profile_id = r->id;
    l->ids->has_profile_id = true;
  }
  uint8_t points = 0U;
  if (r->accepted) {
    points = r->points;
  }
  out[0] = profile_ack(r->id, r->accepted, points);
  return 1U;
}

/* sends the pending frame, taking the next from frame_q first if none is pending; false when there was
 * nothing to send or the send failed (the frame stays pending) */
static bool send_next(link_logic_t* l, ring_t* frame_q) {
  CHECK((l != NULL) && (frame_q != NULL));
  CHECK(frame_q->elem == sizeof(down_frame_t));
  if (!l->has_pending) {
    l->has_pending = ring_pop(frame_q, &l->pending);
  }
  CHECK(l->pending.len <= DOWN_FRAME_MAX);
  bool sent = false;
  if (l->has_pending && link_send(l->pending.bytes, l->pending.len)) {
    l->has_pending = false;
    sent = true;
  }
  return sent;
}

void link_logic_pump_tx(link_logic_t* l, ring_t* frame_q) {
  CHECK((l != NULL) && (frame_q != NULL));
  CHECK(frame_q->elem == sizeof(down_frame_t));
  const size_t bound = frame_q->capacity + 1U;
  CHECK(bound <= (size_t)PUMP_TX_MAX);
  bool sending = true;
  for (size_t i = 0U; sending && (i < bound) && (i < (size_t)PUMP_TX_MAX); i++) {
    sending = send_next(l, frame_q);
  }
}
