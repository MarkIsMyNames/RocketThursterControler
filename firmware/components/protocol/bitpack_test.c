#include "bitpack.h"

#include <stdint.h>
#include <string.h>

#include "unity.h"

enum {
  LOW_NIBBLE = 0x5,
  HIGH_NIBBLE = 0xA,
  NIBBLE_BITS = 4,
  NINE_BIT_MAX = 0x1FF,
  NINE_BITS = 9,
  PACKED_BYTES = 3,
  FILL_BYTE = 0xFF,
  SEVEN_BIT_MAX = 0x7F,
  SEVEN_BITS = 7,
  TWENTY_FIVE_BIT_MAX = 0x1FFFFFF,
  TWENTY_FIVE_BITS = 25,
  WORD_BITS = 32,
  SEVENTEEN_BIT_VALUE = 0x12345,
  SEVENTEEN_BITS = 17,
  ROUND_TRIP_BYTES = 16
};

void setUp(void) {}
void tearDown(void) {}

static void test_lsb_first_layout(void) {
  uint8_t buf[PACKED_BYTES];
  bit_writer_t w;
  bit_writer_init(&w, buf, sizeof buf);
  bit_write(&w, LOW_NIBBLE, NIBBLE_BITS);
  bit_write(&w, HIGH_NIBBLE, NIBBLE_BITS);
  bit_write(&w, NINE_BIT_MAX, NINE_BITS);
  const uint8_t expected[] = {0xA5U, 0xFFU, 0x01U};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, buf, PACKED_BYTES);
}

static void test_round_trip_widths(void) {
  static const struct {
    uint32_t value;
    unsigned bits;
  } cases[] = {{0U, 1U},
               {1U, 1U},
               {SEVEN_BIT_MAX, SEVEN_BITS},
               {TWENTY_FIVE_BIT_MAX, TWENTY_FIVE_BITS},
               {UINT32_MAX, WORD_BITS},
               {SEVENTEEN_BIT_VALUE, SEVENTEEN_BITS}};
  uint8_t buf[ROUND_TRIP_BYTES];
  bit_writer_t w;
  bit_writer_init(&w, buf, sizeof buf);
  for (size_t i = 0U; i < sizeof cases / sizeof cases[0]; i++) {
    bit_write(&w, cases[i].value, cases[i].bits);
  }
  bit_reader_t r;
  bit_reader_init(&r, buf, sizeof buf);
  for (size_t i = 0U; i < sizeof cases / sizeof cases[0]; i++) {
    TEST_ASSERT_EQUAL_HEX32(cases[i].value, bit_read(&r, cases[i].bits));
  }
}

static void test_init_clears_buffer(void) {
  uint8_t buf[PACKED_BYTES];
  (void)memset(buf, FILL_BYTE, sizeof buf);
  bit_writer_t w;
  bit_writer_init(&w, buf, sizeof buf);
  bit_write(&w, 0U, 1U);
  const uint8_t zero[] = {0U, 0U, 0U};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(zero, buf, PACKED_BYTES);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_lsb_first_layout);
  RUN_TEST(test_round_trip_widths);
  RUN_TEST(test_init_clears_buffer);
  return UNITY_END();
}
