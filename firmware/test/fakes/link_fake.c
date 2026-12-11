#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "fakes.h"
#include "link.h"
#include "safe_assert.h"

enum { FAKE_LINK_BYTES = 512 };

static bool link_up;
static uint8_t rx[FAKE_LINK_BYTES];
static size_t rx_len;
static uint8_t tx[FAKE_LINK_BYTES];
static size_t tx_len;
static uint32_t tx_count;
static uint8_t history[FAKE_LINK_HISTORY][FAKE_LINK_HISTORY_BYTES];
static size_t history_len[FAKE_LINK_HISTORY];

void fake_link_reset(void) {
  link_up = true;
  rx_len = 0U;
  tx_len = 0U;
  tx_count = 0U;
  CHECK(link_up);
  CHECK(rx_len == 0U && tx_len == 0U);
}

void fake_link_set_up(bool up) {
  CHECK(rx_len <= sizeof rx);
  link_up = up;
  CHECK(link_up == up);
}

void fake_link_inject(const uint8_t* buf, size_t len) {
  CHECK(buf != NULL);
  CHECK(len <= sizeof rx);
  (void)memcpy(rx, buf, len);
  rx_len = len;
}

size_t fake_link_last_sent(uint8_t* buf, size_t cap) {
  CHECK(buf != NULL);
  CHECK(cap >= tx_len);
  (void)memcpy(buf, tx, tx_len);
  return tx_len;
}

size_t fake_link_sent_nth(uint32_t n, uint8_t* buf, size_t cap) {
  CHECK(buf != NULL && n < tx_count && n < FAKE_LINK_HISTORY);
  CHECK(cap >= history_len[n]);
  (void)memcpy(buf, history[n], history_len[n]);
  return history_len[n];
}

uint32_t fake_link_sent_count(void) {
  CHECK(tx_len <= sizeof tx);
  CHECK(rx_len <= sizeof rx);
  return tx_count;
}

bool link_init(void) {
  CHECK(tx_len <= sizeof tx);
  CHECK(rx_len <= sizeof rx);
  return true;
}

bool link_send(const uint8_t* buf, size_t len) {
  CHECK(buf != NULL);
  CHECK(len <= sizeof tx);
  if (!link_up) {
    return false;
  }
  (void)memcpy(tx, buf, len);
  tx_len = len;
  if (tx_count < FAKE_LINK_HISTORY && len <= FAKE_LINK_HISTORY_BYTES) {
    (void)memcpy(history[tx_count], buf, len);
    history_len[tx_count] = len;
  }
  tx_count++;
  return true;
}

size_t link_recv(uint8_t* buf, size_t cap, uint32_t timeout_ms) {
  CHECK(buf != NULL);
  CHECK(cap >= rx_len);
  (void)timeout_ms;
  const size_t len = rx_len;
  (void)memcpy(buf, rx, len);
  rx_len = 0U;
  return len;
}
