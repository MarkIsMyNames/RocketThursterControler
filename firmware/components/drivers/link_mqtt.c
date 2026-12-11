#include <fcntl.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/poll.h>

#include "core_mqtt.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "link.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "protocol.h"
#include "safe_assert.h"
#include "sdkconfig.h"
#include "wifi.h"

enum {
  MQTT_BUFFER_BYTES = CONFIG_ROCKET_MQTT_BUFFER_BYTES,
  KEEPALIVE_S = CONFIG_ROCKET_MQTT_KEEPALIVE_S,
  RECONNECT_MS = CONFIG_ROCKET_MQTT_RECONNECT_S * 1000,
  CONNECT_TIMEOUT_MS = 400,
  CONNACK_TIMEOUT_MS = 400,
  SOCKET_TIMEOUT_MS = 50,
  TOPIC_BYTES = 128,
  HOST_BYTES = 16,
  PORT_MAX = 65535,
  PORT_DIGITS_MAX = 5,
  DECIMAL = 10,
  QOS_RECORDS = 4,
  US_PER_MS = 1000,
  POLL_STEPS_MAX = 1000,
  NO_SOCKET = -1,
  TRANSPORT_FAILED = -1,
  ONE_SOCKET = 1,
  PACKET_TYPE_MASK = 0xF0,
  PUBLISH_OVERHEAD_BYTES = 16,
  SUBACK_FAILURE_MIN = 0x80,
  LINK_TIMEOUT_MAX_MS = 1000
};

static const char LINK_MQTT_TAG[] = "link_mqtt";
static const char BROKER_URI[] = CONFIG_ROCKET_BROKER_URI;
enum { BROKER_URI_BYTES = sizeof(BROKER_URI) };

_Static_assert((uint32_t)MQTT_BUFFER_BYTES >= ((uint32_t)PROTO_MAX_FRAME + (uint32_t)PUBLISH_OVERHEAD_BYTES),
               "MQTT buffer must hold the largest command");

/* coreMQTT's transport context, defined by the application */
struct NetworkContext {
  int sock;
};

/* all link state: only the link task calls link_send and link_recv */
static struct {
  NetworkContext_t net;
  MQTTContext_t mqtt;
  uint8_t buffer[MQTT_BUFFER_BYTES];
  MQTTPubAckInfo_t outgoing[QOS_RECORDS];
  MQTTPubAckInfo_t incoming[QOS_RECORDS];
  char topic_down[TOPIC_BYTES];
  char topic_up[TOPIC_BYTES];
  char client_id[TOPIC_BYTES];
  struct sockaddr_in broker;
  size_t topic_up_len;
  uint8_t rx[PROTO_MAX_RX];
  size_t rx_len;
  bool connected;
  bool suback_pending;
  bool suback_ok;
  int64_t last_attempt_ms;
} state;

static int64_t now_ms(void) {
  const int64_t us = esp_timer_get_time();
  CHECK(us >= 0);
  const int64_t ms = us / US_PER_MS;
  CHECK((ms >= state.last_attempt_ms) || (state.last_attempt_ms < 0));
  return ms;
}

/* coreMQTT callback (allowlisted) */
static uint32_t mqtt_time_ms(void) {
  const int64_t ms = now_ms();
  CHECK(state.mqtt.getTime != NULL);
  CHECK(state.net.sock != NO_SOCKET);
  return (uint32_t)ms;
}

/* true once the socket is ready for `events` within SOCKET_TIMEOUT_MS */
static bool socket_ready(int sock, short events) {
  CHECK(sock >= 0);
  CHECK((events == POLLIN) || (events == POLLOUT));
  struct pollfd ready = {.fd = sock, .events = events, .revents = 0};
  return poll(&ready, ONE_SOCKET, SOCKET_TIMEOUT_MS) == ONE_SOCKET;
}

/* coreMQTT transport callback (allowlisted): 0 = nothing yet, so no errno test is needed */
static int32_t transport_read(NetworkContext_t* net, void* buf, size_t len) {
  CHECK((net != NULL) && (buf != NULL));
  CHECK((net->sock != NO_SOCKET) && (len <= sizeof(state.buffer)));
  int32_t result = 0;
  if (socket_ready(net->sock, POLLIN)) {
    const ssize_t got = recv(net->sock, buf, len, 0);
    result = (got > 0) ? (int32_t)got : (int32_t)TRANSPORT_FAILED;
  }
  return result;
}

/* coreMQTT transport callback (allowlisted) */
static int32_t transport_send(NetworkContext_t* net, const void* buf, size_t len) {
  CHECK((net != NULL) && (buf != NULL));
  CHECK((net->sock != NO_SOCKET) && (len <= sizeof(state.buffer)));
  int32_t result = 0;
  if (socket_ready(net->sock, POLLOUT)) {
    const ssize_t sent = send(net->sock, buf, len, 0);
    result = (sent >= 0) ? (int32_t)sent : (int32_t)TRANSPORT_FAILED;
  }
  return result;
}

/* every code granted (below 0x80) or the subscription failed */
static void on_suback(const MQTTPacketInfo_t* packet) {
  CHECK(packet != NULL);
  CHECK(packet->type == MQTT_PACKET_TYPE_SUBACK);
  uint8_t* codes = NULL;
  size_t count = 0U;
  const MQTTStatus_t status = MQTT_GetSubAckStatusCodes(packet, &codes, &count);
  bool granted = (status == MQTTSuccess) && (codes != NULL) && (count > 0U);
  for (size_t i = 0U; granted && (i < count) && (i < (size_t)QOS_RECORDS); i++) {
    granted = codes[i] < (uint8_t)SUBACK_FAILURE_MIN;
  }
  state.suback_ok = granted;
  state.suback_pending = false;
}

/* ESP_LOGW expands to nested branches, so the log calls stay out of their callers' complexity */
static void warn_dropped(const MQTTPublishInfo_t* pub) {
  CHECK(pub != NULL);
  CHECK(pub->payloadLength <= UINT32_MAX);
  ESP_LOGW(LINK_MQTT_TAG, "dropped publish of %u bytes", (unsigned)pub->payloadLength);
}

static void warn_disconnected(int sock) {
  CHECK(sock >= 0);
  CHECK(sock == state.net.sock);
  ESP_LOGW(LINK_MQTT_TAG, "disconnected");
}

/* keeps one command datagram from the up topic until link_recv takes it */
static void keep_command(const MQTTPublishInfo_t* pub) {
  CHECK(pub != NULL);
  CHECK(state.topic_up_len > 0U);
  const bool is_up = (pub->topicNameLength == state.topic_up_len) &&
                     (strncmp(pub->pTopicName, state.topic_up, state.topic_up_len) == 0);
  if (!is_up || (pub->payloadLength > sizeof(state.rx)) || (state.rx_len != 0U)) {
    warn_dropped(pub);
  } else {
    (void)memcpy(state.rx, pub->pPayload, pub->payloadLength);
    state.rx_len = pub->payloadLength;
  }
}

/* coreMQTT event callback (allowlisted); its signature is coreMQTT's, so the pointers stay non-const */
static bool on_mqtt_event(MQTTContext_t* ctx, MQTTPacketInfo_t* packet, MQTTDeserializedInfo_t* info,
                          MQTTSuccessFailReasonCode_t* reason, MQTTPropBuilder_t* send_props,
                          MQTTPropBuilder_t* get_props) {
  CHECK((ctx != NULL) && (packet != NULL) && (info != NULL));
  CHECK(ctx == &state.mqtt);
  (void)send_props;
  (void)get_props;
  const MQTTPublishInfo_t* pub = info->pPublishInfo;
  const bool is_publish = ((packet->type & (uint8_t)PACKET_TYPE_MASK) == MQTT_PACKET_TYPE_PUBLISH) && (pub != NULL);
  if (packet->type == MQTT_PACKET_TYPE_SUBACK) {
    on_suback(packet);
  } else if (is_publish) {
    if (reason != NULL) {
      *reason = MQTT_REASON_PUBACK_SUCCESS;
    }
    keep_command(pub);
  } else {
    /* other packets need nothing from the application */
  }
  return true;
}

/* the port after mqtt://<IPv4>: up to five decimal digits, 1 to 65535 */
static bool parse_port(const char* text, size_t len, uint16_t* port) {
  CHECK((text != NULL) && (port != NULL));
  CHECK(len < sizeof(BROKER_URI));
  uint32_t value = 0U;
  bool digits = (len > 0U) && (len <= (size_t)PORT_DIGITS_MAX);
  for (size_t i = 0U; digits && (i < len) && (i < (size_t)PORT_DIGITS_MAX); i++) {
    digits = (text[i] >= '0') && (text[i] <= '9');
    const uint32_t digit = (uint32_t)(uint8_t)text[i] - (uint32_t)(uint8_t)'0';
    value = (value * (uint32_t)DECIMAL) + digit;
  }
  const bool parsed = digits && (value >= 1U) && (value <= (uint32_t)PORT_MAX);
  if (parsed) {
    *port = (uint16_t)value;
  }
  return parsed;
}

/* index of the first ':' in text, or len when there is none */
static size_t colon_at(const char* text, size_t len) {
  CHECK(text != NULL);
  CHECK(len < sizeof(BROKER_URI));
  size_t at = len;
  for (size_t i = 0U; (at == len) && (i < len) && (i < (size_t)BROKER_URI_BYTES); i++) {
    if (text[i] == ':') {
      at = i;
    }
  }
  return at;
}

/* mqtt://<IPv4>[:port] from Kconfig; an IP literal, so no DNS lookup can block the link task */
static bool parse_broker_uri(void) {
  static const char URI_SCHEME[] = "mqtt://";
  static const uint16_t DEFAULT_PORT = 1883U;
  _Static_assert(sizeof(BROKER_URI) > sizeof(URI_SCHEME), "broker_uri needs a host after mqtt://");
  const size_t scheme_len = sizeof(URI_SCHEME) - 1U;
  CHECK(state.net.sock == NO_SOCKET);
  CHECK(sizeof(BROKER_URI) > scheme_len);
  const char* rest = &BROKER_URI[scheme_len];
  const size_t rest_len = strnlen(rest, sizeof(BROKER_URI) - scheme_len);
  const size_t host_len = colon_at(rest, rest_len);
  uint16_t port = DEFAULT_PORT;
  char host[HOST_BYTES] = {0};
  bool parsed = (strncmp(BROKER_URI, URI_SCHEME, scheme_len) == 0) && (host_len > 0U) && (host_len < sizeof(host));
  if (parsed && (host_len < rest_len)) {
    parsed = parse_port(&rest[host_len + 1U], rest_len - host_len - 1U, &port);
  }
  if (parsed) {
    (void)memcpy(host, rest, host_len);
    state.broker = (struct sockaddr_in){.sin_family = AF_INET, .sin_port = htons(port)};
    parsed = inet_pton(AF_INET, host, &state.broker.sin_addr) == 1;
  }
  return parsed;
}

/* out = prefix followed by suffix and a terminating NUL; false if it doesn't fit */
static bool join_name(char* out, const char* prefix, size_t prefix_len, const char* suffix, size_t suffix_len) {
  CHECK((out != NULL) && (prefix != NULL) && (suffix != NULL));
  CHECK((prefix_len < (size_t)TOPIC_BYTES) && (suffix_len < (size_t)TOPIC_BYTES));
  const bool joined = (prefix_len + suffix_len) < (size_t)TOPIC_BYTES;
  if (joined) {
    (void)memcpy(out, prefix, prefix_len);
    (void)memcpy(&out[prefix_len], suffix, suffix_len);
    out[prefix_len + suffix_len] = '\0';
  }
  return joined;
}

static bool build_names(void) {
  static const char TOPIC_PREFIX[] = CONFIG_ROCKET_TOPIC_PREFIX;
  static const char DOWN_SUFFIX[] = "/down";
  static const char UP_SUFFIX[] = "/up";
  static const char CLIENT_SUFFIX[] = "-rocket";
  _Static_assert(sizeof(TOPIC_PREFIX) > 1U, "topic_prefix must not be empty");
  _Static_assert(sizeof(TOPIC_PREFIX) < (size_t)TOPIC_BYTES, "topic_prefix must fit a topic");
  CHECK(state.topic_up_len == 0U);
  const size_t prefix_len = sizeof(TOPIC_PREFIX) - 1U;
  const bool built = join_name(state.topic_down, TOPIC_PREFIX, prefix_len, DOWN_SUFFIX, sizeof(DOWN_SUFFIX) - 1U) &&
                     join_name(state.topic_up, TOPIC_PREFIX, prefix_len, UP_SUFFIX, sizeof(UP_SUFFIX) - 1U) &&
                     join_name(state.client_id, TOPIC_PREFIX, prefix_len, CLIENT_SUFFIX, sizeof(CLIENT_SUFFIX) - 1U);
  if (built) {
    state.topic_up_len = prefix_len + sizeof(UP_SUFFIX) - 1U;
  }
  CHECK(!built || (strnlen(state.topic_up, sizeof(state.topic_up)) == state.topic_up_len));
  return built &&
         ((state.topic_up_len + (size_t)PROTO_MAX_FRAME + (size_t)PUBLISH_OVERHEAD_BYTES) <= (size_t)MQTT_BUFFER_BYTES);
}

static void close_socket(void) {
  CHECK(state.net.sock >= NO_SOCKET);
  CHECK(!state.connected || (state.net.sock != NO_SOCKET));
  if (state.net.sock != NO_SOCKET) {
    warn_disconnected(state.net.sock);
    (void)close(state.net.sock);
  }
  state.net.sock = NO_SOCKET;
  state.connected = false;
}

/* non-blocking connect so a dead broker can't stall the link task past its 1 s alive bit; a connect still in
 * progress fails with a socket error once the socket is writable, so errno isn't needed */
static bool connect_bounded(void) {
  CHECK(state.net.sock >= 0);
  CHECK(state.broker.sin_family == AF_INET);
  const int flags = fcntl(state.net.sock, F_GETFL, 0);
  bool connected = (flags >= 0) && (fcntl(state.net.sock, F_SETFL, flags | O_NONBLOCK) == 0);
  if (connected) {
    const bool immediate = connect(state.net.sock, (const struct sockaddr*)&state.broker, sizeof(state.broker)) == 0;
    struct pollfd writable = {.fd = state.net.sock, .events = POLLOUT, .revents = 0};
    connected = immediate || (poll(&writable, ONE_SOCKET, CONNECT_TIMEOUT_MS) == ONE_SOCKET);
  }
  int err = 0;
  socklen_t err_len = sizeof(err);
  if (connected) {
    connected = (getsockopt(state.net.sock, SOL_SOCKET, SO_ERROR, &err, &err_len) == 0) && (err == 0);
  }
  return connected && (fcntl(state.net.sock, F_SETFL, flags) == 0);
}

static bool open_socket(void) {
  CHECK(state.net.sock == NO_SOCKET);
  CHECK(state.broker.sin_family == AF_INET);
  state.net.sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  const bool opened = (state.net.sock >= 0) && connect_bounded();
  if (!opened) {
    close_socket();
  }
  return opened;
}

/* bounded like CONNACK; a refused or missing SUBACK closes the socket so the next attempt reconnects */
static bool await_suback(void) {
  CHECK(state.net.sock != NO_SOCKET);
  CHECK(state.suback_pending);
  const int64_t deadline = now_ms() + (int64_t)CONNACK_TIMEOUT_MS;
  bool healthy = true;
  for (uint32_t step = 0U; (step < POLL_STEPS_MAX) && healthy && state.suback_pending && (now_ms() < deadline);
       step++) {
    const MQTTStatus_t status = MQTT_ProcessLoop(&state.mqtt);
    healthy = (status == MQTTSuccess) || (status == MQTTNeedMoreBytes);
  }
  return healthy && !state.suback_pending && state.suback_ok;
}

static bool mqtt_session(void) {
  static const char MQTT_USER[] = CONFIG_ROCKET_MQTT_USER;
  static const char MQTT_PASSWORD[] = CONFIG_ROCKET_MQTT_PASSWORD;
  CHECK(state.net.sock != NO_SOCKET);
  CHECK(state.client_id[0] != '\0');
  const MQTTConnectInfo_t info = {.cleanSession = true,
                                  .keepAliveSeconds = KEEPALIVE_S,
                                  .pClientIdentifier = state.client_id,
                                  .clientIdentifierLength = strnlen(state.client_id, sizeof(state.client_id)),
                                  .pUserName = MQTT_USER,
                                  .userNameLength = strnlen(MQTT_USER, sizeof(MQTT_USER)),
                                  .pPassword = MQTT_PASSWORD,
                                  .passwordLength = strnlen(MQTT_PASSWORD, sizeof(MQTT_PASSWORD))};
  bool session_present = false;
  bool ready = MQTT_Connect(&state.mqtt, &info, NULL, CONNACK_TIMEOUT_MS, &session_present, NULL, NULL) == MQTTSuccess;
  const MQTTSubscribeInfo_t sub = {
      .qos = MQTTQoS1, .pTopicFilter = state.topic_up, .topicFilterLength = (uint16_t)state.topic_up_len};
  if (ready) {
    state.suback_pending = true;
    state.suback_ok = false;
    ready = MQTT_Subscribe(&state.mqtt, &sub, 1U, MQTT_GetPacketId(&state.mqtt), NULL) == MQTTSuccess;
  }
  return ready && await_suback();
}

static void log_connected(void) {
  CHECK(state.connected);
  CHECK(state.broker.sin_port != 0U);
  ESP_LOGI(LINK_MQTT_TAG, "connected to broker port %u", (unsigned)ntohs(state.broker.sin_port));
}

/* tries at most once per reconnect interval */
static bool ensure_connected(void) {
  CHECK(!state.connected || (state.net.sock != (int)NO_SOCKET));
  CHECK(state.connected || (state.net.sock == (int)NO_SOCKET));
  const int64_t now = now_ms();
  if (!state.connected && ((now - state.last_attempt_ms) >= (int64_t)RECONNECT_MS)) {
    state.last_attempt_ms = now;
    state.connected = open_socket();
    if (state.connected && !mqtt_session()) {
      close_socket();
    }
    if (state.connected) {
      log_connected();
    }
  }
  return state.connected;
}

bool link_init(void) {
  state.net.sock = NO_SOCKET;
  state.last_attempt_ms = -(int64_t)RECONNECT_MS;
  CHECK(!state.connected);
  CHECK(state.rx_len == 0U);
  const TransportInterface_t transport = {
      .recv = transport_read, .send = transport_send, .writev = NULL, .pNetworkContext = &state.net};
  const MQTTFixedBuffer_t buffer = {.pBuffer = state.buffer, .size = sizeof(state.buffer)};
  const bool ready = parse_broker_uri() && build_names() && wifi_start() &&
                     (MQTT_Init(&state.mqtt, &transport, mqtt_time_ms, on_mqtt_event, &buffer) == MQTTSuccess);
  return ready && (MQTT_InitStatefulQoS(&state.mqtt, state.outgoing, QOS_RECORDS, state.incoming, QOS_RECORDS, NULL,
                                        0U) == MQTTSuccess);
}

bool link_send(const uint8_t* buf, size_t len) {
  CHECK(buf != NULL);
  CHECK(len <= PROTO_MAX_FRAME);
  bool sent = ensure_connected();
  const MQTTPublishInfo_t pub = {.qos = MQTTQoS0,
                                 .pTopicName = state.topic_down,
                                 .topicNameLength = strnlen(state.topic_down, sizeof(state.topic_down)),
                                 .pPayload = buf,
                                 .payloadLength = len};
  if (sent) {
    sent = MQTT_Publish(&state.mqtt, &pub, 0U, NULL) == MQTTSuccess;
    if (!sent) {
      close_socket();
    }
  }
  return sent;
}

/* runs coreMQTT until a command arrives, the deadline passes or the connection fails */
static void pump_until(int64_t deadline) {
  CHECK(state.connected);
  CHECK(deadline >= 0);
  bool healthy = true;
  for (uint32_t step = 0U; (step < POLL_STEPS_MAX) && healthy && (state.rx_len == 0U) && (now_ms() < deadline);
       step++) {
    const MQTTStatus_t status = MQTT_ProcessLoop(&state.mqtt);
    healthy = (status == MQTTSuccess) || (status == MQTTNeedMoreBytes);
  }
  if (!healthy) {
    close_socket();
  }
}

size_t link_recv(uint8_t* buf, size_t cap, uint32_t timeout_ms) {
  CHECK(buf != NULL);
  CHECK((cap >= sizeof(state.rx)) && (timeout_ms <= (uint32_t)LINK_TIMEOUT_MAX_MS));
  if (ensure_connected()) {
    pump_until(now_ms() + (int64_t)timeout_ms);
  } else {
    vTaskDelay(pdMS_TO_TICKS(timeout_ms));
  }
  const size_t len = state.rx_len;
  (void)memcpy(buf, state.rx, len);
  state.rx_len = 0U;
  return len;
}
