#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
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
  DECIMAL = 10,
  QOS_RECORDS = 4,
  US_PER_MS = 1000,
  POLL_STEPS_MAX = 1000,
  NO_SOCKET = -1,
  PACKET_TYPE_MASK = 0xF0,
  PUBLISH_OVERHEAD_BYTES = 16,
  SUBACK_FAILURE_MIN = 0x80
};

static const char TAG[] = "link_mqtt";
static const char BROKER_URI[] = CONFIG_ROCKET_BROKER_URI;
static const char URI_SCHEME[] = "mqtt://";
static const uint16_t DEFAULT_PORT = 1883U;
static const char TOPIC_PREFIX[] = CONFIG_ROCKET_TOPIC_PREFIX;
static const char MQTT_USER[] = CONFIG_ROCKET_MQTT_USER;
static const char MQTT_PASSWORD[] = CONFIG_ROCKET_MQTT_PASSWORD;

_Static_assert(sizeof BROKER_URI > sizeof URI_SCHEME, "broker_uri needs a host after mqtt://");
_Static_assert(sizeof TOPIC_PREFIX > 1U, "topic_prefix must not be empty");
_Static_assert(MQTT_BUFFER_BYTES >= PROTO_MAX_FRAME + PUBLISH_OVERHEAD_BYTES,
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
  CHECK(ms >= state.last_attempt_ms || state.last_attempt_ms < 0);
  return ms;
}

/* coreMQTT callback (allowlisted) */
static uint32_t mqtt_time_ms(void) {
  const int64_t ms = now_ms();
  CHECK(state.mqtt.getTime != NULL);
  CHECK(state.net.sock != NO_SOCKET);
  return (uint32_t)ms;
}

/* coreMQTT transport callback (allowlisted): 0 = nothing yet */
static int32_t transport_recv(NetworkContext_t* net, void* buf, size_t len) {
  CHECK(net != NULL && buf != NULL);
  CHECK(net->sock != NO_SOCKET);
  const ssize_t got = recv(net->sock, buf, len, 0);
  if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
    return 0;
  }
  return (got == 0) ? -1 : (int32_t)got;
}

/* coreMQTT transport callback (allowlisted) */
static int32_t transport_send(NetworkContext_t* net, const void* buf, size_t len) {
  CHECK(net != NULL && buf != NULL);
  CHECK(net->sock != NO_SOCKET);
  const ssize_t sent = send(net->sock, buf, len, 0);
  if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
    return 0;
  }
  return (int32_t)sent;
}

/* every code granted (below 0x80) or the subscription failed */
static void on_suback(MQTTPacketInfo_t* packet) {
  CHECK(packet != NULL);
  CHECK(packet->type == MQTT_PACKET_TYPE_SUBACK);
  uint8_t* codes = NULL;
  size_t count = 0U;
  const MQTTStatus_t status = MQTT_GetSubAckStatusCodes(packet, &codes, &count);
  bool granted = status == MQTTSuccess && codes != NULL && count > 0U;
  for (size_t i = 0U; granted && i < count && i < (size_t)QOS_RECORDS; i++) {
    granted = codes[i] < (uint8_t)SUBACK_FAILURE_MIN;
  }
  state.suback_ok = granted;
  state.suback_pending = false;
}

/* ESP_LOGW expands to nested branches, so the log calls stay out of their callers' complexity */
static void warn_dropped(const MQTTPublishInfo_t* pub) {
  CHECK(pub != NULL);
  CHECK(pub->payloadLength <= UINT32_MAX);
  ESP_LOGW(TAG, "dropped publish of %u bytes", (unsigned)pub->payloadLength);
}

static void warn_disconnected(int sock) {
  CHECK(sock >= 0);
  CHECK(sock == state.net.sock);
  ESP_LOGW(TAG, "disconnected");
}

/* keeps one command datagram from the up topic until link_recv takes it */
static void keep_command(const MQTTPublishInfo_t* pub) {
  CHECK(pub != NULL);
  CHECK(state.topic_up_len > 0U);
  const bool is_up =
      pub->topicNameLength == state.topic_up_len && strncmp(pub->pTopicName, state.topic_up, state.topic_up_len) == 0;
  if (!is_up || pub->payloadLength > sizeof state.rx || state.rx_len != 0U) {
    warn_dropped(pub);
    return;
  }
  (void)memcpy(state.rx, pub->pPayload, pub->payloadLength);
  state.rx_len = pub->payloadLength;
}

/* coreMQTT event callback (allowlisted) */
static bool on_mqtt_event(MQTTContext_t* ctx, MQTTPacketInfo_t* packet, MQTTDeserializedInfo_t* info,
                          MQTTSuccessFailReasonCode_t* reason, MQTTPropBuilder_t* send_props,
                          MQTTPropBuilder_t* get_props) {
  CHECK(ctx != NULL && packet != NULL && info != NULL);
  CHECK(ctx == &state.mqtt);
  (void)send_props;
  (void)get_props;
  if (packet->type == MQTT_PACKET_TYPE_SUBACK) {
    on_suback(packet);
    return true;
  }
  const MQTTPublishInfo_t* pub = info->pPublishInfo;
  if ((packet->type & (uint8_t)PACKET_TYPE_MASK) != MQTT_PACKET_TYPE_PUBLISH || pub == NULL) {
    return true;
  }
  if (reason != NULL) {
    *reason = MQTT_REASON_PUBACK_SUCCESS;
  }
  keep_command(pub);
  return true;
}

/* mqtt://<IPv4>[:port] from Kconfig; an IP literal, so no DNS lookup can block the link task */
static bool parse_port(const char* text, uint16_t* port) {
  CHECK(text != NULL && port != NULL);
  CHECK(text > BROKER_URI && text < &BROKER_URI[sizeof BROKER_URI]);
  char* end = NULL;
  const long value = strtol(text, &end, DECIMAL);
  if (end == text || *end != '\0' || value < 1L || value > (long)PORT_MAX) {
    return false;
  }
  *port = (uint16_t)value;
  return true;
}

static bool parse_broker_uri(void) {
  const size_t scheme_len = sizeof URI_SCHEME - 1U;
  CHECK(state.net.sock == NO_SOCKET);
  if (strncmp(BROKER_URI, URI_SCHEME, scheme_len) != 0) {
    return false;
  }
  const char* rest = &BROKER_URI[scheme_len];
  const size_t rest_len = strnlen(rest, sizeof BROKER_URI - scheme_len);
  const char* colon = memchr(rest, ':', rest_len);
  const size_t host_len = (colon == NULL) ? rest_len : (size_t)(colon - rest);
  char host[HOST_BYTES] = {0};
  if (host_len == 0U || host_len >= sizeof host) {
    return false;
  }
  (void)memcpy(host, rest, host_len);
  uint16_t port = DEFAULT_PORT;
  if (colon != NULL && !parse_port(&colon[1], &port)) {
    return false;
  }
  state.broker = (struct sockaddr_in){.sin_family = AF_INET, .sin_port = htons(port)};
  const bool parsed = inet_pton(AF_INET, host, &state.broker.sin_addr) == 1;
  CHECK(!parsed || state.broker.sin_port != 0U);
  return parsed;
}

static bool build_names(void) {
  CHECK(state.topic_up_len == 0U);
  const int down = snprintf(state.topic_down, sizeof state.topic_down, "%s/down", TOPIC_PREFIX);
  const int up = snprintf(state.topic_up, sizeof state.topic_up, "%s/up", TOPIC_PREFIX);
  const int id = snprintf(state.client_id, sizeof state.client_id, "%s-rocket", TOPIC_PREFIX);
  if (down <= 0 || up <= 0 || id <= 0 || down >= TOPIC_BYTES || up >= TOPIC_BYTES || id >= TOPIC_BYTES) {
    return false;
  }
  state.topic_up_len = (size_t)up;
  CHECK(strnlen(state.topic_up, sizeof state.topic_up) == state.topic_up_len);
  return state.topic_up_len + PROTO_MAX_FRAME + PUBLISH_OVERHEAD_BYTES <= MQTT_BUFFER_BYTES;
}

static void close_socket(void) {
  CHECK(state.net.sock >= NO_SOCKET);
  CHECK(!state.connected || state.net.sock != NO_SOCKET);
  if (state.net.sock != NO_SOCKET) {
    warn_disconnected(state.net.sock);
    (void)close(state.net.sock);
  }
  state.net.sock = NO_SOCKET;
  state.connected = false;
}

/* non-blocking connect so a dead broker can't stall the link task past its 1 s alive bit */
static bool connect_bounded(void) {
  CHECK(state.net.sock >= 0);
  CHECK(state.broker.sin_family == AF_INET);
  const int flags = fcntl(state.net.sock, F_GETFL, 0);
  if (flags < 0 || fcntl(state.net.sock, F_SETFL, flags | O_NONBLOCK) != 0) {
    return false;
  }
  if (connect(state.net.sock, (const struct sockaddr*)&state.broker, sizeof state.broker) != 0 &&
      errno != EINPROGRESS) {
    return false;
  }
  struct pollfd writable = {.fd = state.net.sock, .events = POLLOUT, .revents = 0};
  if (poll(&writable, 1U, CONNECT_TIMEOUT_MS) != 1) {
    return false;
  }
  int err = 0;
  socklen_t err_len = sizeof err;
  if (getsockopt(state.net.sock, SOL_SOCKET, SO_ERROR, &err, &err_len) != 0 || err != 0) {
    return false;
  }
  return fcntl(state.net.sock, F_SETFL, flags) == 0;
}

static bool open_socket(void) {
  CHECK(state.net.sock == NO_SOCKET);
  CHECK(state.broker.sin_family == AF_INET);
  state.net.sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  const bool ok = state.net.sock >= 0 && connect_bounded();
  const struct timeval timeout = {.tv_sec = 0, .tv_usec = SOCKET_TIMEOUT_MS * US_PER_MS};
  if (!ok || setsockopt(state.net.sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout) != 0) {
    close_socket();
    return false;
  }
  return true;
}

/* bounded like CONNACK; a refused or missing SUBACK closes the socket so the next attempt reconnects */
static bool await_suback(void) {
  CHECK(state.net.sock != NO_SOCKET);
  CHECK(state.suback_pending);
  const int64_t deadline = now_ms() + (int64_t)CONNACK_TIMEOUT_MS;
  for (uint32_t step = 0U; step < POLL_STEPS_MAX && state.suback_pending && now_ms() < deadline; step++) {
    const MQTTStatus_t status = MQTT_ProcessLoop(&state.mqtt);
    if (status != MQTTSuccess && status != MQTTNeedMoreBytes) {
      return false;
    }
  }
  return !state.suback_pending && state.suback_ok;
}

static bool mqtt_session(void) {
  CHECK(state.net.sock != NO_SOCKET);
  CHECK(state.client_id[0] != '\0');
  const MQTTConnectInfo_t info = {.cleanSession = true,
                                  .keepAliveSeconds = KEEPALIVE_S,
                                  .pClientIdentifier = state.client_id,
                                  .clientIdentifierLength = strnlen(state.client_id, sizeof state.client_id),
                                  .pUserName = MQTT_USER,
                                  .userNameLength = strnlen(MQTT_USER, sizeof MQTT_USER),
                                  .pPassword = MQTT_PASSWORD,
                                  .passwordLength = strnlen(MQTT_PASSWORD, sizeof MQTT_PASSWORD)};
  bool session_present = false;
  if (MQTT_Connect(&state.mqtt, &info, NULL, CONNACK_TIMEOUT_MS, &session_present, NULL, NULL) != MQTTSuccess) {
    return false;
  }
  const MQTTSubscribeInfo_t sub = {
      .qos = MQTTQoS1, .pTopicFilter = state.topic_up, .topicFilterLength = (uint16_t)state.topic_up_len};
  state.suback_pending = true;
  state.suback_ok = false;
  if (MQTT_Subscribe(&state.mqtt, &sub, 1U, MQTT_GetPacketId(&state.mqtt), NULL) != MQTTSuccess) {
    return false;
  }
  return await_suback();
}

/* tries at most once per reconnect interval */
static bool ensure_connected(void) {
  CHECK(state.net.sock >= NO_SOCKET);
  CHECK(state.connected == (state.net.sock != NO_SOCKET));
  if (state.connected) {
    return true;
  }
  const int64_t now = now_ms();
  if (now - state.last_attempt_ms < RECONNECT_MS) {
    return false;
  }
  state.last_attempt_ms = now;
  if (!open_socket()) {
    return false;
  }
  state.connected = true;
  if (!mqtt_session()) {
    close_socket();
    return false;
  }
  ESP_LOGI(TAG, "connected to broker port %u", (unsigned)ntohs(state.broker.sin_port));
  return true;
}

bool link_init(void) {
  state.net.sock = NO_SOCKET;
  state.last_attempt_ms = -RECONNECT_MS;
  CHECK(!state.connected);
  CHECK(state.rx_len == 0U);
  if (!parse_broker_uri() || !build_names() || !wifi_start()) {
    return false;
  }
  const TransportInterface_t transport = {
      .recv = transport_recv, .send = transport_send, .writev = NULL, .pNetworkContext = &state.net};
  const MQTTFixedBuffer_t buffer = {.pBuffer = state.buffer, .size = sizeof state.buffer};
  if (MQTT_Init(&state.mqtt, &transport, mqtt_time_ms, on_mqtt_event, &buffer) != MQTTSuccess) {
    return false;
  }
  return MQTT_InitStatefulQoS(&state.mqtt, state.outgoing, QOS_RECORDS, state.incoming, QOS_RECORDS, NULL, 0U) ==
         MQTTSuccess;
}

bool link_send(const uint8_t* buf, size_t len) {
  CHECK(buf != NULL);
  CHECK(len <= PROTO_MAX_FRAME);
  if (!ensure_connected()) {
    return false;
  }
  const MQTTPublishInfo_t pub = {.qos = MQTTQoS0,
                                 .pTopicName = state.topic_down,
                                 .topicNameLength = strnlen(state.topic_down, sizeof state.topic_down),
                                 .pPayload = buf,
                                 .payloadLength = len};
  if (MQTT_Publish(&state.mqtt, &pub, 0U, NULL) != MQTTSuccess) {
    close_socket();
    return false;
  }
  return true;
}

size_t link_recv(uint8_t* buf, size_t cap, uint32_t timeout_ms) {
  CHECK(buf != NULL);
  CHECK(cap >= sizeof state.rx);
  if (!ensure_connected()) {
    vTaskDelay(pdMS_TO_TICKS(timeout_ms));
    return 0U;
  }
  const int64_t deadline = now_ms() + (int64_t)timeout_ms;
  for (uint32_t step = 0U; step < POLL_STEPS_MAX && state.rx_len == 0U && now_ms() < deadline; step++) {
    const MQTTStatus_t status = MQTT_ProcessLoop(&state.mqtt);
    if (status != MQTTSuccess && status != MQTTNeedMoreBytes) {
      close_socket();
      return 0U;
    }
  }
  const size_t len = state.rx_len;
  (void)memcpy(buf, state.rx, len);
  state.rx_len = 0U;
  return len;
}
