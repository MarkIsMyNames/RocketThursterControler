#include "bitpack.h"

#include <string.h>

#include "check.h"

enum { BITS_PER_BYTE = 8, MAX_FIELD_BITS = 32, MAX_BUFFER_BYTES = 4096 };

void bit_writer_init(bit_writer_t* w, uint8_t* buf, size_t cap) {
  CHECK(w != NULL);
  CHECK(buf != NULL);
  CHECK(cap <= MAX_BUFFER_BYTES);
  (void)memset(buf, 0, cap);
  w->buf = buf;
  w->cap = cap;
  w->bit_pos = 0U;
}

void bit_write(bit_writer_t* w, uint32_t value, unsigned bits) {
  CHECK(w != NULL);
  CHECK(bits >= 1U && bits <= MAX_FIELD_BITS);
  CHECK(w->bit_pos + bits <= w->cap * BITS_PER_BYTE);
  CHECK(bits == MAX_FIELD_BITS || (value >> bits) == 0U);
  for (unsigned i = 0U; i < bits && i < MAX_FIELD_BITS; i++) {
    const size_t pos = w->bit_pos + i;
    const uint8_t bit = (uint8_t)((value >> i) & 1U);
    w->buf[pos / BITS_PER_BYTE] |= (uint8_t)(bit << (pos % BITS_PER_BYTE));
  }
  w->bit_pos += bits;
}

void bit_reader_init(bit_reader_t* r, const uint8_t* buf, size_t len) {
  CHECK(r != NULL);
  CHECK(buf != NULL);
  CHECK(len <= MAX_BUFFER_BYTES);
  r->buf = buf;
  r->len = len;
  r->bit_pos = 0U;
}

uint32_t bit_read(bit_reader_t* r, unsigned bits) {
  CHECK(r != NULL);
  CHECK(bits >= 1U && bits <= MAX_FIELD_BITS);
  CHECK(r->bit_pos + bits <= r->len * BITS_PER_BYTE);
  uint32_t value = 0U;
  for (unsigned i = 0U; i < bits && i < MAX_FIELD_BITS; i++) {
    const size_t pos = r->bit_pos + i;
    const uint32_t bit = ((uint32_t)r->buf[pos / BITS_PER_BYTE] >> (pos % BITS_PER_BYTE)) & 1U;
    value |= bit << i;
  }
  r->bit_pos += bits;
  return value;
}
