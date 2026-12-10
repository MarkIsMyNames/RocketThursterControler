#ifndef BITPACK_H
#define BITPACK_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
  uint8_t* buf;
  size_t cap;
  size_t bit_pos;
} bit_writer_t;

typedef struct {
  const uint8_t* buf;
  size_t len;
  size_t bit_pos;
} bit_reader_t;

void bit_writer_init(bit_writer_t* w, uint8_t* buf, size_t cap);
void bit_write(bit_writer_t* w, uint32_t value, unsigned bits);
void bit_reader_init(bit_reader_t* r, const uint8_t* buf, size_t len);
uint32_t bit_read(bit_reader_t* r, unsigned bits);

#endif
