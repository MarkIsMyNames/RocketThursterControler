#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { PROTO_MAX_POINTS = 128, PROTO_STATS_SAMPLES = 4, PROTO_MAX_FRAME = 390 };
/* largest datagram the rocket reads, so a SET_PROFILE over PROTO_MAX_FRAME can still be rejected by its ID */
enum { PROTO_MAX_RX = 512 };
/* MQTT QoS per frame direction: STATS may be lost; commands and their ACKs are resent by ID, so need at least once */
enum { PROTO_QOS_TELEMETRY = 0, PROTO_QOS_COMMAND = 1 };

typedef enum {
  FRAME_STATS,
  FRAME_PROFILE_ACK,
  FRAME_RESET_ACK,
  FRAME_DIAG,
  FRAME_SET_PROFILE,
  FRAME_RESET
} frame_type_t;

typedef struct {
  uint16_t time_4s;
  bool flight;
  struct {
    uint8_t thrust;
    uint8_t temp_q;
    uint8_t fuel;
    uint8_t flags;
  } s[PROTO_STATS_SAMPLES];
} stats_t;

typedef struct {
  uint16_t id;
  bool accepted;
  uint8_t points_minus_1;
} profile_ack_t;

typedef struct {
  uint8_t id;
} reset_ack_t;

typedef struct {
  uint8_t reason;
} diag_t;

/* absolute time in 0.1 s */
typedef struct {
  uint16_t id;
  uint8_t count;
  uint32_t time[PROTO_MAX_POINTS];
  uint8_t thrust[PROTO_MAX_POINTS];
} set_profile_t;

typedef struct {
  uint8_t id;
} reset_t;

typedef struct {
  frame_type_t type;
  /* one body per type, only the one for `type` filled: a struct, not a union, so no field is read as
   * another type */
  struct {
    stats_t stats;
    profile_ack_t profile_ack;
    reset_ack_t reset_ack;
    diag_t diag;
    set_profile_t set_profile;
    reset_t reset;
  } body;
} frame_t;

typedef enum {
  PROTO_OK,
  PROTO_ERR_VERSION,
  PROTO_ERR_TYPE,
  PROTO_ERR_CRC,
  PROTO_ERR_LENGTH,
  PROTO_ERR_RANGE,
  PROTO_ERR_BUFFER
} proto_status_t;

proto_status_t frame_encode(const frame_t* in, uint8_t* out, size_t cap, size_t* len);
proto_status_t frame_decode(const uint8_t* in, size_t len, frame_t* out);

#endif
