#ifndef SERVERLINK_H
#define SERVERLINK_H

// La liaison avec le serveur (ADR-0008), sans réseau ni Arduino : ce qui se publie et quand, ce qu'un ordre fait. Le
// réseau est derrière LinkTransport, que lib/MqttLink implémente. Se compile et se teste sur l'hôte.
//
// À appeler d'une seule tâche. Alarm et EventQueue ont leur propre verrou : la détection continue pendant qu'une
// publication attend le réseau.

#include <stddef.h>
#include <stdint.h>

#include "Alarm.h"
#include "EventQueue.h"
#include "OrderGate.h"

#define TOPIC_STATE    "alarme/state"
#define TOPIC_EVENT    "alarme/event"
#define TOPIC_PRESENCE "alarme/presence"
#define TOPIC_ORDER    "alarme/order"
#define TOPIC_REPLY    "alarme/reply"
#define PRESENCE_ONLINE  "online"
#define PRESENCE_OFFLINE "offline"  // publié par le broker, à la place de l'ESP32 disparu

// Sans accusé, un événement est republié après ce délai, avec le même id : le client MQTT, qui le renvoie de lui-même, l'oublie
// sans le dire au bout de 30 s
const uint32_t EVENT_RETRY_MS = 35000;

class LinkTransport {
 public:
  virtual ~LinkTransport() {}
  // Peut attendre le réseau. QoS 1 : le numéro du message, que acknowledged() redonnera, au-dessus de 0. QoS 0 : 0. Échec :
  // négatif
  virtual int publish(const char* topic, const char* payload, int qos, bool retain) = 0;
  virtual bool subscribe(const char* topic) = 0;
};

struct LinkTime {
  uint32_t ms;             // millis()
  uint32_t sincePowerOnS;  // secondes depuis la mise sous tension
  uint32_t date;           // secondes depuis 1970 ; 0 tant que l'heure n'est pas connue
};

class ServerLink {
 public:
  ServerLink(Alarm& alarm, EventQueue& events, OrderGate& gate, LinkTransport& transport);

  void connected(uint32_t nowMs);  // à chaque connexion : tout se republie, et les défis d'avant ne valent plus rien
  void disconnected();
  void acknowledged(int id);       // le broker a reçu ce message

  // Vérifie l'ordre, l'exécute s'il est bon, et répond. ARM, DISARM, ou DELAYS <entrée> <sortie>, en secondes, les deux à la fois
  OrderResult order(const char* text, size_t size, const LinkTime& now, Order& out);

  // À appeler souvent (50 ms) : l'état s'il a changé ou que le défi expire, et l'événement suivant
  void update(const LinkTime& now);

 private:
  void publishState(const LinkTime& now);
  void publishEvent(const LinkTime& now);

  Alarm& alarm_;
  EventQueue& events_;
  OrderGate& gate_;
  LinkTransport& transport_;

  bool connected_, welcomeDue_, stateDue_;
  AlarmState sentState_;
  AlarmDelays sentDelays_;

  // Un événement à la fois, pour garder l'ordre : parti, il reste dans la file jusqu'à l'accusé
  bool inFlight_;
  int inFlightId_;
  uint32_t inFlightRank_, inFlightMs_;
};

// Les messages, en JSON. Rendent la longueur écrite, comme snprintf()
int formatState(char* out, size_t size, AlarmState state, int countdownS, AlarmDelays delays, uint32_t date, const char* challenge);
int formatEvent(char* out, size_t size, const PendingEvent& event, uint32_t series, uint32_t rank, const LinkTime& now);

#endif
