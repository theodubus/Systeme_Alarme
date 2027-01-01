#ifndef TIMEMANAGER_H
#define TIMEMANAGER_H

#include <Arduino.h>
#include <time.h>

// Fuseau : Europe/Paris (CET/CEST), réglé via la variable TZ

// Fonctions
void setupTimezone();            // Fuseau seul, sans réseau : l'heure survit à un redémarrage sans coupure, pas TZ
void setupTime();                // Démarre SNTP (non bloquant)
bool isTimeSynced();             // true dès que l'heure système est valide
bool isDated(time_t at);         // false : pas une date, des secondes depuis la mise sous tension
String formatTime(time_t t);     // Format: "2024-04-19 14:30:45", heure locale
String getFormattedTime();      // Maintenant, au même format
String getSimpleTime();          // Format: "14:30:45"
time_t getCurrentTimestamp();

// Temps depuis la mise sous tension, le seul repère d'un événement tant que l'heure n'est pas synchronisée (ADR-0006).
// Gardé en mémoire RTC, il continue après un redémarrage sans coupure de courant
bool beginPowerClock(bool powerCut, uint32_t unknownMs);  // faux : repart de zéro, ou d'unknownMs s'il est illisible
uint64_t msSincePowerOn();
void savePowerClock();           // à chaque tour de la détection, et par elle seule
time_t powerOnDate();            // date de la mise sous tension ; 0 tant que l'heure n'est pas synchronisée

#endif
