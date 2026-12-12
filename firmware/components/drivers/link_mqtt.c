#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "core_mqtt.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_transport.h"
#include "esp_transport_tcp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "http_parser.h"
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
  QOS_RECORDS = 4,
  US_PER_MS = 1000,
  POLL_STEPS_MAX = 1000,
  PACKET_TYPE_MASK = 0xF0,
  PUBLISH_OVERHEAD_BYTES = 16,
  SUBACK_FAILURE_MIN = 0x80,
  LINK_TIMEOUT_MAX_MS = 1000
};

static const char LINK_MQTT_TAG[] = "link_mqtt";

_Static_assert((uint32_t)MQTT_BUFFER_BYTES >= ((uint32_t)PROTO_MAX_FRAME + (uint32_t)PUBLISH_OVERHEAD_BYTES),
               "MQTT buffer must hold the largest command");

/* coreMQTT's transport context, defined by the application */
struct NetworkContext {
  esp_transport_handle_t transport;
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
  char host[HOST_BYTES];
  uint16_t port;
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
  CHECK(state.net.transport != NULL);
  return (uint32_t)ms;
}

/* coreMQTT transport callback (allowlisted): esp_transport returns 0 on timeout and below 0 on failure,
 * which is what coreMQTT expects */
static int32_t transport_read(NetworkContext_t* net, void* buf, size_t len) {
  CHECK((net != NULL) && (buf != NULL));
  CHECK((net->transport != NULL) && (len <= sizeof(state.buffer)));
  return (int32_t)esp_transport_read(net->transport, (char*)buf, (int)len, SOCKET_TIMEOUT_MS);
}

/* coreMQTT transport callback (allowlisted) */
static int32_t transport_send(NetworkContext_t* net, const void* buf, size_t len) {
  CHECK((net != NULL) && (buf != NULL));
  CHECK((net->transport != NULL) && (len <= sizeof(state.buffer)));
  return (int32_t)esp_transport_write(net->transport, (const char*)buf, (int)len, SOCKET_TIMEOUT_MS);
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

static void warn_disconnected(void) {
  CHECK(state.connected);
  CHECK(state.net.transport != NULL);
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

/* mqtt://<IPv4>[:port] from Kconfig; an IP literal, so no DNS lookup can block the link task */
static bool parse_broker_uri(void) {
  static const char BROKER_URI[] = CONFIG_ROCKET_MQTT_BROKER_URI;
  static const char URI_SCHEME[] = "mqtt";
  static const uint16_t DEFAULT_PORT = 1883U;
  static const uint32_t REQUIRED_FIELDS = (1U << (unsigned)UF_SCHEMA) | (1U << (unsigned)UF_HOST);
  static const uint32_t ALLOWED_FIELDS = REQUIRED_FIELDS | (1U << (unsigned)UF_PORT);
  CHECK(state.host[0] == '\0');
  CHECK(sizeof(BROKER_URI) > 1U);
  struct http_parser_url url;
  http_parser_url_init(&url);
  bool parsed = false;
  if ((http_parser_parse_url(BROKER_URI, sizeof(BROKER_URI) - 1U, 0, &url) == 0) &&
      (((uint32_t)url.field_set & REQUIRED_FIELDS) == REQUIRED_FIELDS) &&
      (((uint32_t)url.field_set & ~ALLOWED_FIELDS) == 0U)) {
    parsed = (url.field_data[UF_SCHEMA].len == (sizeof(URI_SCHEME) - 1U)) &&
             (strncmp(&BROKER_URI[url.field_data[UF_SCHEMA].off], URI_SCHEME, sizeof(URI_SCHEME) - 1U) == 0) &&
             (url.field_data[UF_HOST].len > 0U) && (url.field_data[UF_HOST].len < sizeof(state.host));
  }
  struct in_addr ipv4;
  if (parsed) {
    (void)memcpy(state.host, &BROKER_URI[url.field_data[UF_HOST].off], url.field_data[UF_HOST].len);
    state.host[url.field_data[UF_HOST].len] = '\0';
    state.port = DEFAULT_PORT;
    if (((uint32_t)url.field_set & (1U << (unsigned)UF_PORT)) != 0U) {
      state.port = url.port;
    }
    parsed = (state.port != 0U) && (inet_pton(AF_INET, state.host, &ipv4) == 1);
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
  static const char TOPIC_PREFIX[] = CONFIG_ROCKET_MQTT_TOPIC_PREFIX;
  static const char DOWN_SUFFIX[] = "/" CONFIG_ROCKET_MQTT_DOWN_TOPIC;
  static const char UP_SUFFIX[] = "/" CONFIG_ROCKET_MQTT_UP_TOPIC;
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

static void close_transport(void) {
  CHECK(state.net.transport != NULL);
  CHECK(state.host[0] != '\0');
  if (state.connected) {
    warn_disconnected();
  }
  (void)esp_transport_close(state.net.transport);
  state.connected = false;
}

/* bounded like CONNACK; a refused or missing SUBACK closes the connection so the next attempt reconnects */
static bool await_suback(void) {
  CHECK(state.connected);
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
  CHECK(state.connected);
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
  const MQTTSubscribeInfo_t sub = {.qos = (MQTTQoS_t)PROTO_QOS_COMMAND,
                                   .pTopicFilter = state.topic_up,
                                   .topicFilterLength = (uint16_t)state.topic_up_len};
  if (ready) {
    state.suback_pending = true;
    state.suback_ok = false;
    ready = MQTT_Subscribe(&state.mqtt, &sub, 1U, MQTT_GetPacketId(&state.mqtt), NULL) == MQTTSuccess;
  }
  return ready && await_suback();
}

static void log_connected(void) {
  CHECK(state.connected);
  CHECK(state.port != 0U);
  ESP_LOGI(LINK_MQTT_TAG, "connected to broker port %u", (unsigned)state.port);
}

/* tries at most once per reconnect interval */
static bool ensure_connected(void) {
  CHECK(state.net.transport != NULL);
  CHECK(state.port != 0U);
  const int64_t now = now_ms();
  if (!state.connected && ((now - state.last_attempt_ms) >= (int64_t)RECONNECT_MS)) {
    state.last_attempt_ms = now;
    /* bounded by CONNECT_TIMEOUT_MS, so a dead broker can't stall the link task past its 1 s alive bit */
    state.connected = esp_transport_connect(state.net.transport, state.host, (int)state.port, CONNECT_TIMEOUT_MS) == 0;
    if (state.connected && !mqtt_session()) {
      close_transport();
    }
    if (state.connected) {
      log_connected();
    }
  }
  return state.connected;
}

bool link_init(void) {
  CHECK(state.net.transport == NULL);
  state.last_attempt_ms = -(int64_t)RECONNECT_MS;
  CHECK(!state.connected);
  CHECK(state.rx_len == 0U);
  const TransportInterface_t transport = {
      .recv = transport_read, .send = transport_send, .writev = NULL, .pNetworkContext = &state.net};
  const MQTTFixedBuffer_t buffer = {.pBuffer = state.buffer, .size = sizeof(state.buffer)};
  state.net.transport = esp_transport_tcp_init();
  const bool ready = (state.net.transport != NULL) && parse_broker_uri() && build_names() && wifi_start() &&
                     (MQTT_Init(&state.mqtt, &transport, mqtt_time_ms, on_mqtt_event, &buffer) == MQTTSuccess);
  return ready && (MQTT_InitStatefulQoS(&state.mqtt, state.outgoing, QOS_RECORDS, state.incoming, QOS_RECORDS, NULL,
                                        0U) == MQTTSuccess);
}

bool link_send(const uint8_t* buf, size_t len) {
  CHECK(buf != NULL);
  CHECK(len <= PROTO_MAX_FRAME);
  bool sent = ensure_connected();
  const MQTTPublishInfo_t pub = {.qos = (MQTTQoS_t)PROTO_QOS_TELEMETRY,
                                 .pTopicName = state.topic_down,
                                 .topicNameLength = strnlen(state.topic_down, sizeof(state.topic_down)),
                                 .pPayload = buf,
                                 .payloadLength = len};
  if (sent) {
    sent = MQTT_Publish(&state.mqtt, &pub, 0U, NULL) == MQTTSuccess;
    if (!sent) {
      close_transport();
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
    close_transport();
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
