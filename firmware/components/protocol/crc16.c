#include <stddef.h>
#include <stdint.h>

#include "check.h"
#include "protocol.h"

enum { CRC_INIT = 0xFFFF, CRC_POLY = 0x1021, CRC_TOP_BIT = 0x8000, CRC_MASK = 0xFFFF, BYTE_BITS = 8 };

uint16_t crc16_ccitt_false(const uint8_t* data, size_t len) {
  CHECK(data != NULL);
  CHECK(len <= PROTO_MAX_FRAME);
  uint32_t crc = CRC_INIT;
  for (size_t i = 0U; i < len && i < PROTO_MAX_FRAME; i++) {
    crc ^= (uint32_t)data[i] << BYTE_BITS;
    for (unsigned b = 0U; b < BYTE_BITS; b++) {
      crc = ((crc & CRC_TOP_BIT) != 0U) ? ((crc << 1U) ^ CRC_POLY) : (crc << 1U);
      crc &= CRC_MASK;
    }
  }
  return (uint16_t)crc;
}
