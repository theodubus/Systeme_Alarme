#pragma once
// Le client MQTT d'ESP-IDF et le broker, simulés, sur l'horloge du banc. Repris du vrai client (esp-mqtt bb9c8af) : il a sa
// tâche ; publier attend le verrou qu'il garde pendant une connexion ; un message QoS 1 sans accusé est renvoyé après une
// reconnexion, puis oublié au bout de 30 s sans le dire. Le vrai, contre un vrai broker : tools/verif/mqtt/
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include "esp_task_wdt.h"
#include "freertos/task.h"
typedef const char* esp_event_base_t;
typedef void (*esp_event_handler_t)(void*, esp_event_base_t, int32_t, void*);
enum esp_mqtt_event_id_t { MQTT_EVENT_ANY = -1, MQTT_EVENT_ERROR = 0, MQTT_EVENT_CONNECTED, MQTT_EVENT_DISCONNECTED,
  MQTT_EVENT_SUBSCRIBED, MQTT_EVENT_UNSUBSCRIBED, MQTT_EVENT_PUBLISHED, MQTT_EVENT_DATA };
enum { MQTT_ERROR_TYPE_NONE, MQTT_ERROR_TYPE_TCP_TRANSPORT, MQTT_ERROR_TYPE_CONNECTION_REFUSED };
enum { MQTT_TRANSPORT_OVER_SSL = 2 };
struct esp_mqtt_error_codes_t { int error_type, esp_tls_cert_verify_flags; };
struct esp_mqtt_event_t { int msg_id; char* data; int data_len, total_data_len, current_data_offset; esp_mqtt_error_codes_t* error_handle; };
typedef esp_mqtt_event_t* esp_mqtt_event_handle_t;
struct esp_mqtt_client_config_t {
  const char *host; int port, transport; const char* cert_pem; bool skip_cert_common_name_check; const char *client_id, *username, *password,
  *lwt_topic, *lwt_msg; int lwt_retain, keepalive, reconnect_timeout_ms, message_retransmit_timeout, task_prio, buffer_size;
};
struct MqttMock {
  enum Broker { ABSENT, WORKING, MUTE } broker = ABSENT;  // MUTE : plus rien n'en revient ; la connexion tombe au bout de keepalive
  unsigned long connectMs = 10000, writeMs = 0;           // durée d'un essai raté, et de chaque écriture
  struct Message { std::string topic, payload; int qos; bool retain; int id; unsigned long at; };
  std::vector<Message> received, pending;                 // chez le broker ; sans accusé, dans le client
  std::vector<std::string> incoming;                      // ordres à livrer
  esp_mqtt_client_config_t config = {}; esp_event_handler_t handler = nullptr;
  bool started = false, connected = false, locked = false; int nextId = 100; unsigned long heardAt = 0;

  void emit(int32_t id, esp_mqtt_event_t e = {}) { if (handler) handler(nullptr, "MQTT", id, &e); }
  void reboot() { if (connected) emit(MQTT_EVENT_DISCONNECTED); started = connected = locked = false; pending.clear(); writeMs = 0; }
  void run() {
    for (;;) {
      if (!connected) {
        locked = true; simWait(broker == WORKING ? 200 : connectMs); locked = false;
        if (broker != WORKING) {
          esp_mqtt_error_codes_t error = {MQTT_ERROR_TYPE_TCP_TRANSPORT, 0}; esp_mqtt_event_t e = {}; e.error_handle = &error;
          emit(MQTT_EVENT_ERROR, e); emit(MQTT_EVENT_DISCONNECTED); simWait(config.reconnect_timeout_ms); continue;
        }
        connected = true; heardAt = g_millis; emit(MQTT_EVENT_CONNECTED);
      }
      if (broker == WORKING) heardAt = g_millis;
      if (broker == ABSENT || g_millis - heardAt > config.keepalive * 1000UL) { connected = false; emit(MQTT_EVENT_DISCONNECTED); simWait(config.reconnect_timeout_ms); continue; }
      while (!pending.empty() && g_millis - pending[0].at >= 30000) pending.erase(pending.begin());
      if (broker == WORKING) {
        std::vector<Message> sent; sent.swap(pending);
        for (Message& m : sent) { received.push_back(m); esp_mqtt_event_t e = {}; e.msg_id = m.id; emit(MQTT_EVENT_PUBLISHED, e); }
        std::vector<std::string> texts; texts.swap(incoming);
        for (std::string& text : texts) {
          esp_mqtt_event_t e = {}; e.data = &text[0]; e.data_len = e.total_data_len = text.size(); emit(MQTT_EVENT_DATA, e);
        }
      }
      simWait(20);
    }
  }
};
extern MqttMock g_mqtt;
typedef MqttMock* esp_mqtt_client_handle_t;
inline esp_mqtt_client_handle_t esp_mqtt_client_init(const esp_mqtt_client_config_t* c) { g_mqtt.config = *c; return &g_mqtt; }
inline esp_err_t esp_mqtt_client_register_event(esp_mqtt_client_handle_t c, esp_mqtt_event_id_t, esp_event_handler_t h, void*) { c->handler = h; return ESP_OK; }
inline esp_err_t esp_mqtt_client_start(esp_mqtt_client_handle_t c) {
  c->started = true;
  xTaskCreateStaticPinnedToCore([](void*) { g_mqtt.run(); }, "mqtt", 6144, nullptr, c->config.task_prio, nullptr, nullptr, 0);
  return ESP_OK;
}
inline int esp_mqtt_client_publish(esp_mqtt_client_handle_t c, const char* topic, const char* data, int, int qos, int retain) {
  while (c->locked) simWait(10);
  if (c->writeMs) simWait(c->writeMs);
  if (!c->connected && !qos) return -1;
  MqttMock::Message m = {topic, data, qos, retain != 0, qos ? c->nextId++ : 0, g_millis};
  if (qos) c->pending.push_back(m);
  else if (c->broker == MqttMock::WORKING) c->received.push_back(m);
  return m.id;
}
inline int esp_mqtt_client_subscribe(esp_mqtt_client_handle_t c, const char*, int) { while (c->locked) simWait(10); return c->connected ? c->nextId++ : -1; }
