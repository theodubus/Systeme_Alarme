#include "ServerLink.h"

#include <stdio.h>
#include <string.h>

// Avant 2024, ce ne sont pas des dates mais des secondes depuis la mise sous tension (ADR-0006)
static const uint32_t FIRST_DATE = 1704067200;

// Le champ "t" : la date, ou null
static void formatDate(char out[12], uint32_t date) {
  if (date) snprintf(out, 12, "%lu", (unsigned long)date);
  else strcpy(out, "null");
}

int formatState(char* out, size_t size, AlarmState state, int countdownS, AlarmDelays delays, uint32_t date, const char* challenge) {
  char t[12];
  formatDate(t, date);
  return snprintf(out, size, "{\"state\":\"%s\",\"countdown\":%d,\"entryDelay\":%lu,\"exitDelay\":%lu,\"t\":%s,\"challenge\":\"%s\"}",
                  alarmStateCode(state), countdownS, (unsigned long)delays.entryS, (unsigned long)delays.exitS, t, challenge);
}

int formatEvent(char* out, size_t size, const PendingEvent& event, uint32_t series, uint32_t rank, const LinkTime& now) {
  uint32_t date = event.at, age = 0;
  if (event.at < FIRST_DATE) {
    age = now.sincePowerOnS > event.at ? now.sincePowerOnS - event.at : 0;
    date = now.date ? now.date - age : 0;
  }
  int n = snprintf(out, size, "{\"id\":\"%08lx-%lu\",\"e\":\"%s\",", (unsigned long)series, (unsigned long)rank, event.event);
  if (n < 0 || (size_t)n >= size) return n;
  if (date) return n + snprintf(out + n, size - n, "\"t\":%lu}", (unsigned long)date);
  return n + snprintf(out + n, size - n, "\"t\":null,\"age\":%lu}", (unsigned long)age);
}

// Un nombre entier de quatre chiffres au plus, précédé d'une espace. Avance `text` après lui
static bool readNumber(const char*& text, uint32_t& value) {
  if (*text++ != ' ') return false;
  const char* first = text;
  for (value = 0; *text >= '0' && *text <= '9' && text - first < 4; text++) value = value * 10 + (*text - '0');
  return text > first;
}

static bool readDelays(const char* action, AlarmDelays& delays) {
  static const char NAME[] = "DELAYS";
  if (strncmp(action, NAME, sizeof(NAME) - 1)) return false;
  const char* rest = action + sizeof(NAME) - 1;
  return readNumber(rest, delays.entryS) && readNumber(rest, delays.exitS) && !*rest;
}

ServerLink::ServerLink(Alarm& alarm, EventQueue& events, OrderGate& gate, LinkTransport& transport)
    : alarm_(alarm), events_(events), gate_(gate), transport_(transport), connected_(false), welcomeDue_(false),
      stateDue_(false), sentState_(DISARMED), sentDelays_(), inFlight_(false), inFlightId_(0), inFlightRank_(0),
      inFlightMs_(0) {}

void ServerLink::connected(uint32_t nowMs) {
  connected_ = welcomeDue_ = stateDue_ = true;
  gate_.renew(nowMs);
}

// L'événement parti sans accusé le reste : le client MQTT le renvoie lui-même s'il se reconnecte à temps
void ServerLink::disconnected() { connected_ = false; }

void ServerLink::acknowledged(int id) {
  if (!inFlight_ || id != inFlightId_) return;
  events_.removeOldest(inFlightRank_);
  inFlight_ = false;
}

OrderResult ServerLink::order(const char* text, size_t size, const LinkTime& now, Order& out) {
  OrderResult result = gate_.check(text, size, now.ms, out);
  if (result == ORDER_OK) {
    AlarmDelays delays;
    if (!strcmp(out.action, "DISARM")) alarm_.disarm();
    else if (!strcmp(out.action, "ARM")) alarm_.arm(now.ms);
    else if (!readDelays(out.action, delays)) result = ORDER_ACTION;
    else if (!alarm_.setDelays(delays.entryS, delays.exitS)) result = ORDER_BOUNDS;
  }
  if (result == ORDER_OK) {
    gate_.renew(now.ms);  // servi une fois
    stateDue_ = true;
  }
  // La signature, et non le défi, que deux ordres donnés en même temps partagent : chacun doit reconnaître sa réponse
  char json[128];
  snprintf(json, sizeof(json), "{\"signature\":\"%s\",\"result\":\"%s\"}", out.signature, orderResultCode(result));
  transport_.publish(TOPIC_REPLY, json, 0, false);
  return result;
}

void ServerLink::update(const LinkTime& now) {
  if (!connected_) return;
  if (welcomeDue_) {
    // S'abonner d'abord : qui lit « online » ou un défi peut donner un ordre aussitôt
    if (!transport_.subscribe(TOPIC_ORDER) || transport_.publish(TOPIC_PRESENCE, PRESENCE_ONLINE, 0, true) < 0) return;
    welcomeDue_ = false;
  }
  if (gate_.expired(now.ms)) {
    gate_.renew(now.ms);
    stateDue_ = true;
  }
  publishState(now);
  publishEvent(now);
}

// En QoS 0 : renvoyé après une reconnexion, un vieil état écraserait le nouveau chez le broker
void ServerLink::publishState(const LinkTime& now) {
  AlarmState state = alarm_.state();
  AlarmDelays delays = alarm_.delays();
  if (!stateDue_ && state == sentState_ && delays.entryS == sentDelays_.entryS && delays.exitS == sentDelays_.exitS) return;
  char json[200];
  formatState(json, sizeof(json), state, alarm_.countdownSeconds(now.ms), delays, now.date, gate_.enabled() ? gate_.challenge() : "");
  if (transport_.publish(TOPIC_STATE, json, 0, true) < 0) {
    stateDue_ = true;
    return;
  }
  sentState_ = state;
  sentDelays_ = delays;
  stateDue_ = false;
}

void ServerLink::publishEvent(const LinkTime& now) {
  if (inFlight_ && now.ms - inFlightMs_ < EVENT_RETRY_MS) return;
  inFlight_ = false;
  PendingEvent event;
  uint32_t rank;
  if (!events_.oldest(event, rank)) return;
  char json[128];
  formatEvent(json, sizeof(json), event, events_.series(), rank, now);
  int id = transport_.publish(TOPIC_EVENT, json, 1, false);
  if (id <= 0) return;  // la connexion tombe : au prochain tour, ou à la prochaine connexion
  inFlight_ = true;
  inFlightId_ = id;
  inFlightRank_ = rank;
  inFlightMs_ = now.ms;
}
