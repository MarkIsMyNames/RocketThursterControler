#include <string.h>

#include "bitpack.h"
#include "crc16.h"
#include "protocol.h"
#include "safe_assert.h"

enum {
  NIBBLE_BITS = 4,
  NIBBLE_MASK = 0x0F,
  TYPE_COUNT = 6,
  CRC_BYTES = 2,
  OVERHEAD_BYTES = 3,
  BYTE_BITS = 8,
  BYTE_MASK = 0xFF,
  STATS_BYTES = 17,
  PROFILE_ACK_BYTES = 6,
  SHORT_BYTES = 4,
  PROFILE_EMPTY_BYTES = 5,
  PROFILE_FIRST_BYTES = 9,
  PROFILE_POINT_BYTES = 3,
  MAX_THRUST = 100,
  THRUST_BITS = 7,
  TIME_4S_BITS = 11,
  TEMP_BITS = 8,
  FUEL_BITS = 7,
  FLAG_BITS = 3,
  ID16_BITS = 16,
  ID8_BITS = 8,
  POINTS_BITS = 7,
  REASON_BITS = 4,
  FIRST_TIME_BITS = 25,
  GAP_BITS = 17
};

_Static_assert(PROTOCOL_VERSION >= 0 && PROTOCOL_VERSION <= NIBBLE_MASK, "protocol version is 4 bits");

static bool fits(uint32_t value, unsigned bits) {
  CHECK(bits >= 1U);
  CHECK(bits < 32U);
  return (value >> bits) == 0U;
}

static proto_status_t field_status(uint32_t value, unsigned bits) {
  CHECK(bits >= 1U);
  CHECK(bits < 32U);
  if (fits(value, bits)) {
    return PROTO_OK;
  }
  return PROTO_ERR_RANGE;
}

static size_t profile_bytes(const set_profile_t* p) {
  CHECK(p != NULL);
  CHECK(p->count <= PROTO_MAX_POINTS);
  return (p->count == 0U) ? (size_t)PROFILE_EMPTY_BYTES
                          : (size_t)PROFILE_FIRST_BYTES + ((size_t)PROFILE_POINT_BYTES * (p->count - 1U));
}

static proto_status_t validate_stats(const stats_t* s, size_t* need) {
  CHECK(s != NULL);
  CHECK(need != NULL);
  *need = STATS_BYTES;
  if (!fits(s->time_4s, TIME_4S_BITS)) {
    return PROTO_ERR_RANGE;
  }
  for (size_t i = 0U; i < PROTO_STATS_SAMPLES; i++) {
    if (s->s[i].thrust > MAX_THRUST || !fits(s->s[i].fuel, FUEL_BITS) || !fits(s->s[i].flags, FLAG_BITS)) {
      return PROTO_ERR_RANGE;
    }
  }
  return PROTO_OK;
}

static proto_status_t validate_profile(const set_profile_t* p, size_t* need) {
  CHECK(p != NULL);
  CHECK(need != NULL);
  if (p->count > PROTO_MAX_POINTS) {
    return PROTO_ERR_RANGE;
  }
  *need = profile_bytes(p);
  if (p->count != 0U && !fits(p->time[0], FIRST_TIME_BITS)) {
    return PROTO_ERR_RANGE;
  }
  for (size_t i = 0U; i < p->count && i < PROTO_MAX_POINTS; i++) {
    if (p->thrust[i] > MAX_THRUST) {
      return PROTO_ERR_RANGE;
    }
    if (i != 0U && (p->time[i] <= p->time[i - 1U] || !fits(p->time[i] - p->time[i - 1U], GAP_BITS))) {
      return PROTO_ERR_RANGE;
    }
  }
  return PROTO_OK;
}

static proto_status_t validate(const frame_t* in, size_t* need) {
  CHECK(in != NULL);
  CHECK(need != NULL);
  switch (in->type) {
    case FRAME_STATS:
      return validate_stats(&in->body.stats, need);
    case FRAME_PROFILE_ACK:
      *need = PROFILE_ACK_BYTES;
      return field_status(in->body.profile_ack.points_minus_1, POINTS_BITS);
    case FRAME_RESET_ACK:
    case FRAME_RESET:
      *need = SHORT_BYTES;
      return PROTO_OK;
    case FRAME_DIAG:
      *need = SHORT_BYTES;
      return field_status(in->body.diag.reason, REASON_BITS);
    case FRAME_SET_PROFILE:
      return validate_profile(&in->body.set_profile, need);
    default:
      return PROTO_ERR_TYPE;
  }
}

static void write_stats(const stats_t* s, bit_writer_t* w) {
  CHECK(s != NULL);
  CHECK(w != NULL);
  bit_write(w, s->time_4s, TIME_4S_BITS);
  bit_write(w, (uint32_t)s->flight, 1U);
  for (size_t i = 0U; i < PROTO_STATS_SAMPLES; i++) {
    bit_write(w, s->s[i].thrust, THRUST_BITS);
    bit_write(w, s->s[i].temp_q, TEMP_BITS);
    bit_write(w, s->s[i].fuel, FUEL_BITS);
    bit_write(w, s->s[i].flags, FLAG_BITS);
  }
}

static void write_profile(const set_profile_t* p, bit_writer_t* w) {
  CHECK(p != NULL);
  CHECK(w != NULL);
  bit_write(w, p->id, ID16_BITS);
  for (size_t i = 0U; i < p->count && i < PROTO_MAX_POINTS; i++) {
    if (i == 0U) {
      bit_write(w, p->time[0], FIRST_TIME_BITS);
    } else {
      bit_write(w, p->time[i] - p->time[i - 1U], GAP_BITS);
    }
    bit_write(w, p->thrust[i], THRUST_BITS);
  }
}

static void write_body(const frame_t* in, bit_writer_t* w) {
  CHECK(in != NULL);
  CHECK(w != NULL);
  switch (in->type) {
    case FRAME_STATS:
      write_stats(&in->body.stats, w);
      break;
    case FRAME_PROFILE_ACK:
      bit_write(w, in->body.profile_ack.id, ID16_BITS);
      bit_write(w, (uint32_t)in->body.profile_ack.accepted, 1U);
      bit_write(w, in->body.profile_ack.points_minus_1, POINTS_BITS);
      break;
    case FRAME_RESET_ACK:
      bit_write(w, in->body.reset_ack.id, ID8_BITS);
      break;
    case FRAME_DIAG:
      bit_write(w, in->body.diag.reason, REASON_BITS);
      bit_write(w, 0U, REASON_BITS);
      break;
    case FRAME_SET_PROFILE:
      write_profile(&in->body.set_profile, w);
      break;
    case FRAME_RESET:
      bit_write(w, in->body.reset.id, ID8_BITS);
      break;
    default:
      CHECK(false);
      break;
  }
}

proto_status_t frame_encode(const frame_t* in, uint8_t* out, size_t cap, size_t* len) {
  CHECK(in != NULL);
  CHECK(out != NULL);
  CHECK(len != NULL);
  size_t need = 0U;
  const proto_status_t status = validate(in, &need);
  if (status != PROTO_OK) {
    return status;
  }
  if (need > cap) {
    return PROTO_ERR_BUFFER;
  }
  bit_writer_t w;
  bit_writer_init(&w, out, need - CRC_BYTES);
  bit_write(&w, PROTOCOL_VERSION, NIBBLE_BITS);
  bit_write(&w, (uint32_t)in->type, NIBBLE_BITS);
  write_body(in, &w);
  const uint16_t crc = crc16_ccitt_false(out, need - CRC_BYTES);
  out[need - 2U] = (uint8_t)(crc & BYTE_MASK);
  out[need - 1U] = (uint8_t)(crc >> BYTE_BITS);
  *len = need;
  return PROTO_OK;
}

static proto_status_t check_profile_length(size_t len) {
  CHECK(len >= OVERHEAD_BYTES);
  if (len == PROFILE_EMPTY_BYTES) {
    return PROTO_OK;
  }
  if (len < PROFILE_FIRST_BYTES || (len - PROFILE_FIRST_BYTES) % PROFILE_POINT_BYTES != 0U) {
    return PROTO_ERR_LENGTH;
  }
  const proto_status_t status = (len > PROTO_MAX_FRAME) ? PROTO_ERR_RANGE : PROTO_OK;
  CHECK(status != PROTO_OK || (len - PROFILE_FIRST_BYTES) / PROFILE_POINT_BYTES < PROTO_MAX_POINTS);
  return status;
}

static proto_status_t length_is(size_t len, size_t want) {
  CHECK(len >= OVERHEAD_BYTES);
  CHECK(want >= OVERHEAD_BYTES);
  return (len == want) ? PROTO_OK : PROTO_ERR_LENGTH;
}

static proto_status_t check_length(const frame_t* f, size_t len) {
  CHECK(f != NULL);
  CHECK(len >= OVERHEAD_BYTES);
  switch (f->type) {
    case FRAME_STATS:
      return length_is(len, STATS_BYTES);
    case FRAME_PROFILE_ACK:
      return length_is(len, PROFILE_ACK_BYTES);
    case FRAME_RESET_ACK:
    case FRAME_DIAG:
    case FRAME_RESET:
      return length_is(len, SHORT_BYTES);
    case FRAME_SET_PROFILE:
      return check_profile_length(len);
    default:
      return PROTO_ERR_TYPE;
  }
}

static proto_status_t read_stats(bit_reader_t* r, stats_t* s) {
  CHECK(r != NULL);
  CHECK(s != NULL);
  proto_status_t status = PROTO_OK;
  s->time_4s = (uint16_t)bit_read(r, TIME_4S_BITS);
  s->flight = bit_read(r, 1U) != 0U;
  for (size_t i = 0U; i < PROTO_STATS_SAMPLES; i++) {
    s->s[i].thrust = (uint8_t)bit_read(r, THRUST_BITS);
    s->s[i].temp_q = (uint8_t)bit_read(r, TEMP_BITS);
    s->s[i].fuel = (uint8_t)bit_read(r, FUEL_BITS);
    s->s[i].flags = (uint8_t)bit_read(r, FLAG_BITS);
    if (s->s[i].thrust > MAX_THRUST) {
      status = PROTO_ERR_RANGE;
    }
  }
  return status;
}

static proto_status_t read_profile(bit_reader_t* r, size_t len, set_profile_t* p) {
  CHECK(r != NULL);
  CHECK(p != NULL);
  p->id = (uint16_t)bit_read(r, ID16_BITS);
  p->count = (len == PROFILE_EMPTY_BYTES) ? 0U : (uint8_t)(1U + ((len - PROFILE_FIRST_BYTES) / PROFILE_POINT_BYTES));
  proto_status_t status = PROTO_OK;
  for (size_t i = 0U; i < p->count && i < PROTO_MAX_POINTS; i++) {
    if (i == 0U) {
      p->time[0] = bit_read(r, FIRST_TIME_BITS);
    } else {
      const uint32_t gap = bit_read(r, GAP_BITS);
      if (gap == 0U) {
        status = PROTO_ERR_RANGE;
      }
      p->time[i] = p->time[i - 1U] + gap;
    }
    p->thrust[i] = (uint8_t)bit_read(r, THRUST_BITS);
    if (p->thrust[i] > MAX_THRUST) {
      status = PROTO_ERR_RANGE;
    }
  }
  return status;
}

static proto_status_t read_body(bit_reader_t* r, size_t len, frame_t* out) {
  CHECK(r != NULL);
  CHECK(out != NULL);
  switch (out->type) {
    case FRAME_STATS:
      return read_stats(r, &out->body.stats);
    case FRAME_PROFILE_ACK:
      out->body.profile_ack.id = (uint16_t)bit_read(r, ID16_BITS);
      out->body.profile_ack.accepted = bit_read(r, 1U) != 0U;
      out->body.profile_ack.points_minus_1 = (uint8_t)bit_read(r, POINTS_BITS);
      return PROTO_OK;
    case FRAME_RESET_ACK:
      out->body.reset_ack.id = (uint8_t)bit_read(r, ID8_BITS);
      return PROTO_OK;
    case FRAME_DIAG:
      out->body.diag.reason = (uint8_t)bit_read(r, REASON_BITS);
      return PROTO_OK;
    case FRAME_SET_PROFILE:
      return read_profile(r, len, &out->body.set_profile);
    case FRAME_RESET:
      out->body.reset.id = (uint8_t)bit_read(r, ID8_BITS);
      return PROTO_OK;
    default:
      return PROTO_ERR_TYPE;
  }
}

proto_status_t frame_decode(const uint8_t* in, size_t len, frame_t* out) {
  CHECK(in != NULL);
  CHECK(out != NULL);
  if (len < OVERHEAD_BYTES) {
    return PROTO_ERR_LENGTH;
  }
  const unsigned version = in[0] & NIBBLE_MASK;
  const unsigned type = (unsigned)in[0] >> NIBBLE_BITS;
  if (version != PROTOCOL_VERSION) {
    return PROTO_ERR_VERSION;
  }
  if (type >= TYPE_COUNT) {
    return PROTO_ERR_TYPE;
  }
  (void)memset(out, 0, sizeof *out);
  out->type = (frame_type_t)type;
  const proto_status_t length_status = check_length(out, len);
  if (length_status != PROTO_OK) {
    return length_status;
  }
  const uint16_t sent_crc = (uint16_t)(in[len - 2U] | ((unsigned)in[len - 1U] << BYTE_BITS));
  if (crc16_ccitt_false(in, len - CRC_BYTES) != sent_crc) {
    return PROTO_ERR_CRC;
  }
  bit_reader_t r;
  bit_reader_init(&r, &in[1], len - OVERHEAD_BYTES);
  return read_body(&r, len, out);
}
