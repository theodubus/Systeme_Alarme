#ifndef ALARM_H
#define ALARM_H

// Machine à états de l'alarme, sans Arduino (ADR-0001) : l'heure est passée en argument,
// l'état et les délais se sauvegardent par AlarmStore, les événements sortent par un rappel. L'alerte sort par
// AlertOutput (ADR-0002). Délais d'entrée et de sortie : ADR-0007.
// Se compile et se teste sur l'hôte (test/), comme sur l'ESP32.
//
// Partagé entre la tâche de détection (update) et le serveur web (arm, disarm, lectures) : chaque appel prend le même
// verrou (ADR-0005). AlarmStore, AlertOutput et le rappel sont appelés verrou pris : ils ne doivent ni attendre le
// réseau, la carte SD ou la console, ni rappeler le module.

#include <stdint.h>

#include <mutex>

#include "AlertOutput.h"

// Délais réglables, en secondes. Entrée : mouvement détecté → alerte. Sortie : armement → mouvement pris en compte
struct AlarmDelays {
  uint32_t entryS;
  uint32_t exitS;
};

// Bornés, pour qu'une erreur de saisie ne neutralise pas l'alarme ni n'empêche de la désarmer à temps
const uint32_t ENTRY_DELAY_DEFAULT_S = 30, ENTRY_DELAY_MIN_S = 10, ENTRY_DELAY_MAX_S = 120;
const uint32_t EXIT_DELAY_DEFAULT_S = 30, EXIT_DELAY_MAX_S = 120;  // 0 : armée aussitôt

// Valeurs sauvegardées en NVS : ne pas réordonner, ajouter en fin seulement. ARMING, le délai de sortie, ne l'est
// jamais : ARMED_CALM à sa place, donc un redémarrage finit ce délai au lieu de le prolonger
enum AlarmState : uint8_t { DISARMED, ARMED_CALM, MOTION_DETECTED, ALERT, ARMING };

// Le nom d'un état pour la page web et le serveur : DISARMED, ARMING, CALM, MOTION, ALERT
const char* alarmStateCode(AlarmState s);

// Sauvegarde de l'état et des délais : un redémarrage (coupure, crash) ne désarme pas l'alarme
class AlarmStore {
 public:
  virtual ~AlarmStore() {}
  virtual uint8_t load(uint8_t fallback) = 0;  // valeur sauvegardée, ou fallback si aucune
  virtual void save(uint8_t value) = 0;
  virtual AlarmDelays loadDelays(AlarmDelays fallback) = 0;  // de même, délai par délai
  virtual void saveDelays(AlarmDelays delays) = 0;
};

class Alarm {
 public:
  // Reçoit le nom de chaque événement du journal : ALARM_ON, ALARM_OFF, MOTION_START,
  // MOTION_STOP, ALERT_START
  typedef void (*EventFn)(const char* event);

  Alarm(AlarmStore& store, AlertOutput& output, EventFn onEvent);

  // Restaure l'état sauvegardé (désarmé s'il n'y en a pas ou s'il est inconnu) et les délais (celui par défaut à la
  // place d'un délai absent ou hors bornes), sans les réécrire ; un délai d'entrée en cours repart en entier à nowMs,
  // la sortie d'une alerte reprend aussitôt
  void begin(uint32_t nowMs);

  // Un tour de boucle : motion = mouvement vu par le PIR (déjà filtré), nowMs = millis().
  // Finit par commander la sortie d'alerte : active en ALERT, inactive dans tout autre état
  void update(bool motion, uint32_t nowMs);

  void arm(uint32_t nowMs);  // DISARMED → ARMING, ou ARMED_CALM sans délai de sortie ; sans effet dans un autre état
  void disarm();             // tout état → DISARMED ; sans effet si déjà désarmé

  // Règle et sauvegarde les deux délais ; false, sans rien changer, si l'un est hors bornes. Un délai en cours garde la
  // durée avec laquelle il a commencé
  bool setDelays(uint32_t entryS, uint32_t exitS);
  AlarmDelays delays() const;

  AlarmState state() const;

  // Secondes avant la fin du délai en cours, d'entrée ou de sortie ; 0 hors d'un délai
  int countdownSeconds(uint32_t nowMs) const;

 private:
  // Appelées verrou pris
  void setState(AlarmState s);
  void emit(const char* event);
  void startDelay(uint32_t seconds, uint32_t nowMs);
  bool delayOver(uint32_t nowMs) const;

  mutable std::mutex mutex_;

  AlarmStore& store_;
  AlertOutput& output_;
  EventFn onEvent_;
  AlarmState state_;
  AlarmDelays delays_;
  uint32_t delayStartMs_;  // le délai en cours, d'entrée ou de sortie
  uint32_t delayMs_;
};

#endif
