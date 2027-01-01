#include "MqttLink.h"

#include <Arduino.h>
#include <esp_system.h>
#include <freertos/queue.h>
#include <mbedtls/md.h>
#include <mqtt_client.h>
#include <string.h>

#include <atomic>

#include "ServerLink.h"
#include "TimeManager.h"
#include "WiFiManager.h"

#if !defined(MQTT_HOST) && __has_include("MqttConfig.h")
#include "MqttConfig.h"
#endif
#ifndef MQTT_HOST
#define MQTT_HOST ""
#define MQTT_PORT 0
#define MQTT_USER ""
#define MQTT_PASSWORD ""
#define MQTT_ORDER_KEY ""
#define MQTT_BROKER_CERT ""
#endif

// Le broker déclare l'ESP32 absent après une fois et demie ce délai sans nouvelles, qu'il ne contrôle que toutes les 6 s
// environ (Mosquitto 2.0.18, mesuré) : 23 s au plus
const int KEEPALIVE_S = 10;
const int RECONNECT_MS = 5000;
// Sous la détection (5), au-dessus de loop() (1) : un ordre agit même si loop() calcule ou reste figée
const UBaseType_t LINK_PRIORITY = 2;
const uint32_t LINK_STACK_BYTES = 6144;  // comme la tâche du client MQTT, qui écrit aussi en TLS
const uint32_t LINK_PERIOD_MS = 50;

// Ce que la tâche du client MQTT laisse à la tâche `liaison`, sans jamais attendre
struct ReceivedOrder {
  uint16_t size;  // 0 : trop long pour être un ordre
  char text[ORDER_MAX];
};
enum Failure : int { NO_FAILURE, UNREACHABLE, BAD_CERTIFICATE, BAD_CREDENTIALS, ORDERS_FORBIDDEN };
static QueueHandle_t orders;
static std::atomic<bool> up(false);
static std::atomic<uint32_t> connections(0);
static std::atomic<int> acknowledged(0);
static std::atomic<int> failure(NO_FAILURE);

static void onMqttEvent(void*, esp_event_base_t, int32_t id, void* data) {
  esp_mqtt_event_handle_t event = static_cast<esp_mqtt_event_handle_t>(data);
  switch (id) {
    case MQTT_EVENT_CONNECTED:
      connections++;
      up = true;
      break;
    case MQTT_EVENT_DISCONNECTED:
      up = false;
      break;
    case MQTT_EVENT_PUBLISHED:
      acknowledged = event->msg_id;
      break;
    case MQTT_EVENT_SUBSCRIBED:
      if (event->data_len > 0 && static_cast<uint8_t>(event->data[0]) == 0x80) failure = ORDERS_FORBIDDEN;
      break;
    case MQTT_EVENT_ERROR:
      if (event->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) failure = BAD_CREDENTIALS;
      else failure = event->error_handle->esp_tls_cert_verify_flags ? BAD_CERTIFICATE : UNREACHABLE;
      break;
    case MQTT_EVENT_DATA: {  // seul TOPIC_ORDER est demandé ; un broker qui en envoie un autre ne peut pas le signer
      if (event->current_data_offset > 0) break;  // suite d'un message trop long, déjà signalé
      ReceivedOrder order;
      order.size = event->total_data_len <= static_cast<int>(sizeof(order.text)) ? event->data_len : 0;
      memcpy(order.text, event->data, order.size);
      xQueueSend(orders, &order, 0);  // pleine : l'ordre est perdu, qui l'a donné n'aura pas de réponse
      break;
    }
    default:
      break;
  }
}

class MqttTransport : public LinkTransport {
 public:
  bool begin() {
    esp_mqtt_client_config_t config = {};
    config.host = MQTT_HOST;
    config.port = MQTT_PORT;
    config.transport = MQTT_TRANSPORT_OVER_SSL;
    // Le certificat du broker est le seul accepté, donc son nom n'a pas à être vérifié en plus
    config.cert_pem = MQTT_BROKER_CERT;
    config.skip_cert_common_name_check = true;
    config.client_id = "alarme-esp32";
    config.username = MQTT_USER;
    config.password = MQTT_PASSWORD;
    config.lwt_topic = TOPIC_PRESENCE;
    config.lwt_msg = PRESENCE_OFFLINE;
    config.lwt_retain = 1;
    config.keepalive = KEEPALIVE_S;
    config.reconnect_timeout_ms = RECONNECT_MS;
    config.message_retransmit_timeout = 5000;  // par défaut 1 s, un doublon à chaque accusé un peu lent
    config.task_prio = LINK_PRIORITY;          // par défaut 5, celle de la détection
    config.buffer_size = 512;
    client_ = esp_mqtt_client_init(&config);
    return client_ && esp_mqtt_client_register_event(client_, MQTT_EVENT_ANY, onMqttEvent, nullptr) == ESP_OK &&
           esp_mqtt_client_start(client_) == ESP_OK;
  }
  int publish(const char* topic, const char* payload, int qos, bool retain) override {
    return esp_mqtt_client_publish(client_, topic, payload, 0, qos, retain);
  }
  bool subscribe(const char* topic) override { return esp_mqtt_client_subscribe(client_, topic, 1) >= 0; }

 private:
  esp_mqtt_client_handle_t client_ = nullptr;
};

static void hardwareRandom(void* out, size_t size) { esp_fill_random(out, size); }

static bool hmacSha256(const uint8_t* key, size_t keySize, const char* data, size_t size, uint8_t mac[32]) {
  return mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), key, keySize,
                         reinterpret_cast<const uint8_t*>(data), size, mac) == 0;
}

static LinkTime linkNow() {
  LinkTime now;
  now.ms = millis();
  now.sincePowerOnS = msSincePowerOn() / 1000;
  now.date = isTimeSynced() ? time(nullptr) : 0;
  return now;
}

static const char* failureText(int f) {
  switch (f) {
    case BAD_CERTIFICATE:  return "[Liaison] Echec : certificat du serveur refuse";
    case BAD_CREDENTIALS:  return "[Liaison] Echec : identifiant ou mot de passe refuse";
    case ORDERS_FORBIDDEN: return "[Liaison] Le serveur ne laisse pas recevoir d'ordres";
    default:               return "[Liaison] Echec : serveur injoignable";
  }
}

// La même panne se dit une fois, pas toutes les 5 s
static void logConnection(bool isUp) {
  static bool wasUp = false;
  static int lastFailure = NO_FAILURE;
  if (isUp != wasUp) {
    Serial.println(isUp ? "[Liaison] Connectee au serveur" : "[Liaison] Coupee, reconnexion auto...");
    wasUp = isUp;
    if (isUp) lastFailure = NO_FAILURE;
  }
  int f = failure.exchange(NO_FAILURE);
  if (f == NO_FAILURE || f == lastFailure) return;
  lastFailure = f;
  Serial.println(failureText(f));
}

struct LinkParts {
  Alarm* alarm;
  EventQueue* events;
};

static void linkTask(void* arg) {
  LinkParts* parts = static_cast<LinkParts*>(arg);
  MqttTransport transport;
  OrderGate gate(MQTT_ORDER_KEY, hardwareRandom, hmacSha256);
  ServerLink link(*parts->alarm, *parts->events, gate, transport);
  if (!gate.enabled()) Serial.println("[Liaison] Pas de cle d'ordres : armer et desarmer par le serveur sont refuses");

  while (!isWiFiConnected()) vTaskDelay(pdMS_TO_TICKS(500));
  while (!transport.begin()) {
    Serial.println("[Liaison] Client MQTT impossible a demarrer");
    vTaskDelay(pdMS_TO_TICKS(60000));
  }

  uint32_t seen = 0;
  for (;;) {
    ReceivedOrder order;
    bool received = xQueueReceive(orders, &order, pdMS_TO_TICKS(LINK_PERIOD_MS)) == pdTRUE;
    LinkTime now = linkNow();
    bool isUp = up;
    uint32_t count = connections;
    logConnection(isUp);
    if (!isUp) {
      link.disconnected();
    } else if (count != seen) {  // coupée puis revenue entre deux tours : c'est une nouvelle connexion aussi
      seen = count;
      link.connected(now.ms);
    }
    if (int id = acknowledged.exchange(0)) link.acknowledged(id);
    if (received) {
      Order parsed;
      OrderResult result = link.order(order.text, order.size, now, parsed);
      if (result == ORDER_OK) Serial.printf("[Liaison] Ordre recu : %s\n", parsed.action);
      else Serial.printf("[Liaison] Ordre refuse : %s\n", orderResultCode(result));
    }
    link.update(now);
  }
}

bool mqttLinkConfigured() { return MQTT_HOST[0] != 0; }

// Pile et descripteur réservés à la compilation, comme ceux de la détection
TaskHandle_t startMqttLink(Alarm& alarm, EventQueue& events) {
  if (!mqttLinkConfigured()) return nullptr;
  static StackType_t stack[LINK_STACK_BYTES];
  static StaticTask_t taskBuffer;
  static LinkParts parts;
  parts = {&alarm, &events};
  orders = xQueueCreate(4, sizeof(ReceivedOrder));
  if (!orders) return nullptr;
  return xTaskCreateStaticPinnedToCore(linkTask, "liaison", LINK_STACK_BYTES, &parts, LINK_PRIORITY, stack, &taskBuffer,
                                       ARDUINO_RUNNING_CORE);
}
