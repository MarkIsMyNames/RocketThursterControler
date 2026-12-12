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
  THRUST_BITS = PROTO_THRUST_BITS,
  TIME_4S_BITS = PROTO_TIME_4S_BITS,
  TEMP_BITS = 8,
  FUEL_BITS = 7,
  FLAG_BITS = 3,
  ID16_BITS = 16,
  ID8_BITS = 8,
  POINTS_BITS = 7,
  REASON_BITS = 4,
  FIRST_TIME_BITS = PROTO_FIRST_TIME_BITS,
  GAP_BITS = 17
};

_Static_assert(PROTOCOL_VERSION >= 0, "protocol version is unsigned");
_Static_assert(PROTOCOL_VERSION <= NIBBLE_MASK, "protocol version is 4 bits");

static bool fits(uint32_t value, unsigned bits) {
  CHECK(bits >= 1U);
  CHECK(bits < 32U);
  bool fitting = true;
  if ((value >> bits) != 0U) {
    fitting = false;
  }
  return fitting;
}

static proto_status_t field_status(uint32_t value, unsigned bits) {
  CHECK(bits >= 1U);
  CHECK(bits < 32U);
  proto_status_t status = PROTO_ERR_RANGE;
  if (fits(value, bits)) {
    status = PROTO_OK;
  }
  return status;
}

static size_t profile_bytes(const set_profile_t* p) {
  CHECK(p != NULL);
  CHECK(p->count <= PROTO_MAX_POINTS);
  return (p->count == 0U) ? (size_t)PROFILE_EMPTY_BYTES
                          : ((size_t)PROFILE_FIRST_BYTES + ((size_t)PROFILE_POINT_BYTES * (p->count - 1U)));
}

static bool sample_valid(const stats_t* s, size_t i) {
  CHECK(s != NULL);
  CHECK(i < (size_t)PROTO_STATS_SAMPLES);
  bool valid = false;
  if ((s->s[i].thrust <= (uint8_t)MAX_THRUST) && fits(s->s[i].fuel, FUEL_BITS) && fits(s->s[i].flags, FLAG_BITS)) {
    valid = true;
  }
  return valid;
}

static proto_status_t validate_stats(const stats_t* s, size_t* need) {
  CHECK(s != NULL);
  CHECK(need != NULL);
  *need = STATS_BYTES;
  bool valid = fits(s->time_4s, TIME_4S_BITS);
  for (size_t i = 0U; valid && (i < PROTO_STATS_SAMPLES); i++) {
    valid = sample_valid(s, i);
  }
  proto_status_t status = PROTO_ERR_RANGE;
  if (valid) {
    status = PROTO_OK;
  }
  return status;
}

/* point i's thrust in range, and its time after the previous point's by a gap that fits */
static bool sent_point_valid(const set_profile_t* p, size_t i) {
  CHECK(p != NULL);
  CHECK(i < (size_t)PROTO_MAX_POINTS);
  bool time_valid = false;
  if (i == 0U) {
    time_valid = fits(p->time[0], FIRST_TIME_BITS);
  } else if ((p->time[i] > p->time[i - 1U]) && fits(p->time[i] - p->time[i - 1U], GAP_BITS)) {
    time_valid = true;
  } else {
    time_valid = false;
  }
  bool valid = false;
  if (time_valid && (p->thrust[i] <= (uint8_t)MAX_THRUST)) {
    valid = true;
  }
  return valid;
}

static proto_status_t validate_profile(const set_profile_t* p, size_t* need) {
  CHECK(p != NULL);
  CHECK(need != NULL);
  bool valid = p->count <= PROTO_MAX_POINTS;
  if (valid) {
    *need = profile_bytes(p);
  }
  for (size_t i = 0U; valid && (i < p->count) && (i < PROTO_MAX_POINTS); i++) {
    valid = sent_point_valid(p, i);
  }
  proto_status_t status = PROTO_ERR_RANGE;
  if (valid) {
    status = PROTO_OK;
  }
  return status;
}

static proto_status_t validate(const frame_t* in, size_t* need) {
  CHECK(in != NULL);
  CHECK(need != NULL);
  proto_status_t status = PROTO_OK;
  switch (in->type) {
    case FRAME_STATS:
      status = validate_stats(&in->body.stats, need);
      break;
    case FRAME_PROFILE_ACK:
      *need = PROFILE_ACK_BYTES;
      status = field_status(in->body.profile_ack.points_minus_1, POINTS_BITS);
      break;
    case FRAME_RESET_ACK:
    case FRAME_RESET:
      *need = SHORT_BYTES;
      break;
    case FRAME_DIAG:
      *need = SHORT_BYTES;
      status = field_status(in->body.diag.reason, REASON_BITS);
      break;
    case FRAME_SET_PROFILE:
      status = validate_profile(&in->body.set_profile, need);
      break;
    default:
      status = PROTO_ERR_TYPE;
      break;
  }
  return status;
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
  for (size_t i = 0U; (i < p->count) && (i < PROTO_MAX_POINTS); i++) {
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
  CHECK((in != NULL) && (out != NULL));
  CHECK((len != NULL) && (cap <= (size_t)PROTO_MAX_RX));
  size_t need = 0U;
  proto_status_t status = validate(in, &need);
  if ((status == PROTO_OK) && (need > cap)) {
    status = PROTO_ERR_BUFFER;
  }
  if (status == PROTO_OK) {
    bit_writer_t w;
    bit_writer_init(&w, out, need - CRC_BYTES);
    bit_write(&w, PROTOCOL_VERSION, NIBBLE_BITS);
    bit_write(&w, (uint32_t)in->type, NIBBLE_BITS);
    write_body(in, &w);
    const uint16_t crc = crc16_ccitt_false(out, need - CRC_BYTES);
    out[need - CRC_BYTES] = (uint8_t)((uint32_t)crc & (uint32_t)BYTE_MASK);
    out[need - 1U] = (uint8_t)((uint32_t)crc >> (uint32_t)BYTE_BITS);
    *len = need;
  }
  return status;
}

static proto_status_t check_profile_length(size_t len) {
  CHECK(len >= OVERHEAD_BYTES);
  CHECK(len <= (size_t)PROTO_MAX_RX);
  proto_status_t status = PROTO_OK;
  if (len != (size_t)PROFILE_EMPTY_BYTES) {
    if ((len < (size_t)PROFILE_FIRST_BYTES) ||
        (((len - (size_t)PROFILE_FIRST_BYTES) % (size_t)PROFILE_POINT_BYTES) != 0U)) {
      status = PROTO_ERR_LENGTH;
    } else if (len > (size_t)PROTO_MAX_FRAME) {
      status = PROTO_ERR_RANGE;
    } else {
      status = PROTO_OK;
    }
  }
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
  proto_status_t status = PROTO_ERR_TYPE;
  switch (f->type) {
    case FRAME_STATS:
      status = length_is(len, STATS_BYTES);
      break;
    case FRAME_PROFILE_ACK:
      status = length_is(len, PROFILE_ACK_BYTES);
      break;
    case FRAME_RESET_ACK:
    case FRAME_DIAG:
    case FRAME_RESET:
      status = length_is(len, SHORT_BYTES);
      break;
    case FRAME_SET_PROFILE:
      status = check_profile_length(len);
      break;
    default:
      status = PROTO_ERR_TYPE;
      break;
  }
  return status;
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
    if (s->s[i].thrust > (uint8_t)MAX_THRUST) {
      status = PROTO_ERR_RANGE;
    }
  }
  return status;
}

/* reads point i; false if its gap is 0 or its thrust over MAX_THRUST */
static bool read_point(bit_reader_t* r, set_profile_t* p, size_t i) {
  CHECK((r != NULL) && (p != NULL));
  CHECK(i < (size_t)PROTO_MAX_POINTS);
  bool valid = true;
  if (i == 0U) {
    p->time[0] = bit_read(r, FIRST_TIME_BITS);
  } else {
    const uint32_t gap = bit_read(r, GAP_BITS);
    valid = gap != 0U;
    p->time[i] = p->time[i - 1U] + gap;
  }
  p->thrust[i] = (uint8_t)bit_read(r, THRUST_BITS);
  if (p->thrust[i] > (uint8_t)MAX_THRUST) {
    valid = false;
  }
  return valid;
}

static proto_status_t read_profile(bit_reader_t* r, size_t len, set_profile_t* p) {
  CHECK((r != NULL) && (p != NULL));
  CHECK((len >= (size_t)PROFILE_EMPTY_BYTES) && (len <= (size_t)PROTO_MAX_FRAME));
  p->id = (uint16_t)bit_read(r, ID16_BITS);
  p->count = (len == (size_t)PROFILE_EMPTY_BYTES)
                 ? 0U
                 : (uint8_t)(1U + ((len - (size_t)PROFILE_FIRST_BYTES) / (size_t)PROFILE_POINT_BYTES));
  bool valid = true;
  for (size_t i = 0U; (i < p->count) && (i < PROTO_MAX_POINTS); i++) {
    if (!read_point(r, p, i)) {
      valid = false;
    }
  }
  proto_status_t status = PROTO_ERR_RANGE;
  if (valid) {
    status = PROTO_OK;
  }
  return status;
}

static proto_status_t read_body(bit_reader_t* r, size_t len, frame_t* out) {
  CHECK((r != NULL) && (out != NULL));
  CHECK((len >= (size_t)OVERHEAD_BYTES) && (len <= (size_t)PROTO_MAX_FRAME));
  proto_status_t status = PROTO_OK;
  switch (out->type) {
    case FRAME_STATS:
      status = read_stats(r, &out->body.stats);
      break;
    case FRAME_PROFILE_ACK:
      out->body.profile_ack.id = (uint16_t)bit_read(r, ID16_BITS);
      out->body.profile_ack.accepted = bit_read(r, 1U) != 0U;
      out->body.profile_ack.points_minus_1 = (uint8_t)bit_read(r, POINTS_BITS);
      break;
    case FRAME_RESET_ACK:
      out->body.reset_ack.id = (uint8_t)bit_read(r, ID8_BITS);
      break;
    case FRAME_DIAG:
      out->body.diag.reason = (uint8_t)bit_read(r, REASON_BITS);
      break;
    case FRAME_SET_PROFILE:
      status = read_profile(r, len, &out->body.set_profile);
      break;
    case FRAME_RESET:
      out->body.reset.id = (uint8_t)bit_read(r, ID8_BITS);
      break;
    default:
      status = PROTO_ERR_TYPE;
      break;
  }
  return status;
}

/* version, type and length from the header; the CRC is checked once these hold */
static proto_status_t check_header(const uint8_t* in, size_t len, frame_t* out) {
  CHECK((in != NULL) && (out != NULL));
  CHECK((len >= (size_t)OVERHEAD_BYTES) && (len <= (size_t)PROTO_MAX_RX));
  const unsigned version = (unsigned)in[0] & (unsigned)NIBBLE_MASK;
  const unsigned type = (unsigned)in[0] >> (unsigned)NIBBLE_BITS;
  proto_status_t status = PROTO_OK;
  if (version != (unsigned)PROTOCOL_VERSION) {
    status = PROTO_ERR_VERSION;
  } else if (type >= (unsigned)TYPE_COUNT) {
    status = PROTO_ERR_TYPE;
  } else {
    out->type = (frame_type_t)type;
    status = check_length(out, len);
  }
  return status;
}

proto_status_t frame_decode(const uint8_t* in, size_t len, frame_t* out) {
  CHECK(in != NULL);
  CHECK(out != NULL);
  (void)memset(out, 0, sizeof(*out));
  proto_status_t status = PROTO_ERR_LENGTH;
  /* the bridge passes whatever arrived, so a bad length is an error, not a failed CHECK */
  if ((len >= (size_t)OVERHEAD_BYTES) && (len <= (size_t)PROTO_MAX_RX)) {
    status = check_header(in, len, out);
  }
  if (status == PROTO_OK) {
    const uint16_t sent_crc =
        (uint16_t)((uint32_t)in[len - CRC_BYTES] | ((uint32_t)in[len - 1U] << (uint32_t)BYTE_BITS));
    status = (crc16_ccitt_false(in, len - CRC_BYTES) == sent_crc) ? PROTO_OK : PROTO_ERR_CRC;
  }
  if (status == PROTO_OK) {
    bit_reader_t r;
    bit_reader_init(&r, &in[1], len - OVERHEAD_BYTES);
    status = read_body(&r, len, out);
  }
  return status;
}
