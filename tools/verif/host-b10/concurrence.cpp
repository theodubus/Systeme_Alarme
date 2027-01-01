// Le module Alarm partagé entre deux fils (ADR-0005) : la détection le fait avancer pendant que le serveur web arme,
// désarme et lit, et la file du journal, que les deux remplissent et que le second vide. Un troisième, la liaison avec le
// serveur (ADR-0008), publie l'état et vide sa propre file. Compilé avec ThreadSanitizer,
// qui signale (code non nul) tout accès hors d'un verrou ; le journal obtenu doit rester une suite que la machine à
// états permet.
#include "Alarm.h"
#include "EventQueue.h"
#include "ServerLink.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
struct Store : AlarmStore {
  uint8_t value = DISARMED;
  AlarmDelays delays = {ENTRY_DELAY_DEFAULT_S, 0};
  uint8_t load(uint8_t) override { return value; }
  void save(uint8_t v) override { value = v; }
  AlarmDelays loadDelays(AlarmDelays) override { return delays; }
  void saveDelays(AlarmDelays d) override { delays = d; }
};
struct Output : AlertOutput {
  bool active = false;
  void update(bool a, uint32_t) override { active = a; }
};
static EventQueueMemory memory;
static EventQueue queue(memory);
static std::atomic<int> lost(0);
static EventQueueMemory unsentMemory;
static EventQueue unsent(unsentMemory);
static void record(const char* e) { if (!queue.push(e, 1)) lost++; unsent.pushLatest(e, 1); }
// Un broker qui répond aussitôt : les événements qu'il reçoit, leur nom et leur rang
struct Broker : LinkTransport {
  std::vector<std::string> names; std::vector<unsigned long> ranks; int id = 0, states = 0;
  int publish(const char* topic, const char* payload, int qos, bool) override {
    if (!strcmp(topic, TOPIC_STATE)) states++;
    if (!qos) return 0;
    unsigned long series, rank; char name[16];
    if (sscanf(payload, "{\"id\":\"%lx-%lu\",\"e\":\"%15[A-Z_]\"", &series, &rank, name) == 3) { names.push_back(name); ranks.push_back(rank); }
    return ++id;
  }
  bool subscribe(const char*) override { return true; }
};
static std::vector<std::string> events;
static void drain() { PendingEvent e; while (queue.take(e)) events.push_back(e.event); }

// Sans délai de sortie, puis avec : le serveur web règle alors aussi les délais, et arme à l'heure de la détection
static int run(bool withExit) {
  const uint32_t TURN_MS = ENTRY_DELAY_DEFAULT_S * 1000 / 4;
  Store store; Output output; Alarm alarm(store, output, record);
  if (withExit) store.delays.exitS = 1;
  events.clear(); queue.begin(false); unsent.begin(false);
  alarm.begin(0);
  // Le serveur web attend, entre deux gestes, que la détection ait fait au moins un tour : les deux fils s'entremêlent
  // même sur une machine chargée. Compteur sans synchronisation (relaxed), qui ne cache pas un accès hors du verrou
  std::atomic<uint32_t> turns(0); std::atomic<bool> done(false); const auto relaxed = std::memory_order_relaxed;
  std::thread detection([&] {
    for (uint32_t i = 0; !done.load(relaxed); i++) {
      alarm.update(i % 3 == 0, i * TURN_MS); turns.store(i + 1, relaxed);
      std::this_thread::yield();
    }
  });
  std::thread web([&] {
    for (int i = 0; i < 1000; i++) {
      uint32_t now = turns.load(relaxed) * TURN_MS;
      if (i % 2) alarm.disarm(); else alarm.arm(now);
      if (withExit) alarm.setDelays(ENTRY_DELAY_MIN_S + i % 20, 1);
      if (alarm.state() > (withExit ? ARMING : ALERT) || alarm.countdownSeconds(0) < 0) { printf("  ECHEC lecture impossible\n"); exit(1); }
      if (alarm.delays().entryS < ENTRY_DELAY_MIN_S) { printf("  ECHEC delai impossible\n"); exit(1); }
      drain();
      uint32_t seen = turns.load(relaxed); while (turns.load(relaxed) == seen) std::this_thread::yield();
    }
    done.store(true, relaxed);
  });
  Broker broker;
  std::thread liaison([&] {
    OrderGate gate("", [](void* out, size_t n) { memset(out, 7, n); }, nullptr); ServerLink link(alarm, unsent, gate, broker);
    link.connected(0); PendingEvent waiting;
    while (!done.load(relaxed) || unsent.peek(0, waiting)) { link.update({turns.load(relaxed), 1, 0}); link.acknowledged(broker.id); std::this_thread::yield(); }
  });
  detection.join(); web.join(); liaison.join(); drain();
  // Le serveur a la même suite que le journal ; un rang manquant dit un événement oublié, file pleine
  bool sent = broker.states > 1 && broker.ranks.size() > EventQueueMemory::CAPACITY;
  for (size_t i = 0; i < broker.ranks.size(); i++) sent = sent && broker.ranks[i] < events.size() && broker.names[i] == events[broker.ranks[i]] && (!i || broker.ranks[i] > broker.ranks[i - 1]);
  if (!sent) { printf("  ECHEC la liaison n'a pas recu la suite du journal (%zu sur %zu)\n", broker.ranks.size(), events.size()); return 1; }
  AlarmState s = DISARMED; int alerts = 0;
  for (size_t i = 0; i < events.size(); i++) {
    const std::string& e = events[i];
    bool moving = s == MOTION_DETECTED, stopped = i && events[i - 1] == "MOTION_STOP";
    bool ok = e == "ALARM_ON" ? s == DISARMED : e == "MOTION_START" ? s == ARMED_CALM : e == "ALERT_START" ? moving
            : e == "MOTION_STOP" ? moving : e == "ALARM_OFF" ? (moving ? stopped : s != DISARMED) : false;
    if (!ok) { printf("  ECHEC evenement %zu impossible : %s\n", i, e.c_str()); return 1; }
    if (e == "ALARM_ON") s = ARMED_CALM; else if (e == "MOTION_START") s = MOTION_DETECTED;
    else if (e == "ALERT_START") { s = ALERT; alerts++; } else if (e == "ALARM_OFF") s = DISARMED;
  }
  bool ok = s == alarm.state() && s == store.value && lost == 0;
  printf("  %s trois fils%s, %zu evenements (%d alertes) : suite permise, etat final sauvegarde, %zu recus par le serveur\n", ok ? "OK  " : "ECHEC",
         withExit ? ", delai de sortie" : "", events.size(), alerts, broker.ranks.size());
  return ok ? 0 : 1;
}

int main() { return run(false) || run(true); }
