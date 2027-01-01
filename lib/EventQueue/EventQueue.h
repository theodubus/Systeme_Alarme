#ifndef EVENTQUEUE_H
#define EVENTQUEUE_H

// File des événements qui attendent d'être écrits au journal (ADR-0005), d'avoir une date (ADR-0006) ou d'être reçus par
// le serveur (ADR-0008), sans Arduino.
// Elle vit dans une mémoire que l'appelant fournit et que rien n'initialise (mémoire RTC de l'ESP32) : un redémarrage
// sans coupure de courant la garde, et l'alerte partie pendant que loop() était figée atteint quand même le journal.

#include <stdint.h>

#include <mutex>

struct PendingEvent {
  char event[16];  // nom de l'événement, fini par un zéro
  uint32_t at;     // instant de l'événement : secondes depuis 1970, ou depuis la mise sous tension s'il n'a pas de date
};

// Sans constructeur ni valeur initiale : le contenu d'avant le redémarrage doit rester
struct EventQueueMemory {
  static const uint32_t CAPACITY = 48;
  PendingEvent items[CAPACITY];
  uint32_t first, count;
  uint32_t series;  // donnée quand la file repart vide : avec le rang, elle nomme un événement sans jamais resservir
  uint32_t left;    // événements déjà sortis, pris ou oubliés : le rang du plus ancien encore là
  uint32_t check;  // somme de ce qui précède : fausse, le contenu n'est pas le nôtre
};

class EventQueue {
 public:
  explicit EventQueue(EventQueueMemory& memory) : m_(memory) {}

  // keep : garder ce qui attendait avant un redémarrage sans coupure de courant, s'il est lisible ; sinon, file vide,
  // nouvelle série
  void begin(bool keep, uint32_t newSeries = 0);

  // N'attendent jamais, sinon l'autre tâche le temps d'une copie
  bool push(const char* event, uint32_t at);  // faux : file pleine, événement refusé
  bool take(PendingEvent& out);               // faux : file vide ; sinon le plus ancien, retiré
  bool peek(uint32_t index, PendingEvent& out);  // lit sans retirer, 0 le plus ancien ; faux : pas tant d'événements

  // Pour qui ne retire un événement qu'une fois sûr qu'il est arrivé, pendant qu'une autre tâche en ajoute
  bool pushLatest(const char* event, uint32_t at);   // pleine, elle oublie le plus ancien ; faux s'il a fallu
  bool oldest(PendingEvent& out, uint32_t& rank);    // le lit avec son rang, sans le retirer ; faux : file vide
  bool removeOldest(uint32_t rank);                  // faux, sans rien retirer : ce rang est déjà sorti
  uint32_t series();

 private:
  // Appelées verrou pris
  void append(const char* event, uint32_t at);
  void dropFirst();
  uint32_t computeCheck() const;

  EventQueueMemory& m_;
  std::mutex mutex_;
};

#endif
