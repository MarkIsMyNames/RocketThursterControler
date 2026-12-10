#include <stdint.h>

#include "protocol.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_crc_check_value(void) {
  const uint8_t text[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  TEST_ASSERT_EQUAL_HEX16(0x29B1U, crc16_ccitt_false(text, sizeof text));
}

static void test_crc_of_nothing_is_init(void) {
  const uint8_t none[1] = {0U};
  TEST_ASSERT_EQUAL_HEX16(0xFFFFU, crc16_ccitt_false(none, 0U));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_crc_check_value);
  RUN_TEST(test_crc_of_nothing_is_init);
  return UNITY_END();
}
