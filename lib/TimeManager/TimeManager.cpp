#include "TimeManager.h"

#include <esp_attr.h>
#include <esp_timer.h>

// Toute date antérieure signifie que l'horloge n'a pas encore été réglée
// (l'ESP32 démarre au 1er janvier 1970).
static const time_t MIN_VALID_EPOCH = 1704067200;  // 2024-01-01 00:00:00 UTC

// Europe/Paris, heure d'été / heure d'hiver automatique
static const char TIMEZONE[] = "CET-1CEST,M3.5.0,M10.5.0/3";

void setupTimezone() {
  setenv("TZ", TIMEZONE, 1);
  tzset();
}

void setupTime() {
  // Non bloquant : SNTP synchronise en arrière-plan et réessaie tout seul.
  configTzTime(TIMEZONE, "pool.ntp.org");
  Serial.println("[Time] Synchronisation NTP demarree");
}

bool isDated(time_t at) {
  return at >= MIN_VALID_EPOCH;
}

bool isTimeSynced() {
  return isDated(time(nullptr));
}

// Mémoire RTC, que rien n'initialise. L'inverse, écrit avec, dit si la valeur lue est la nôtre
RTC_NOINIT_ATTR static uint64_t savedMs;
RTC_NOINIT_ATTR static uint64_t savedInverse;
static uint64_t beforeBootMs = 0;

bool beginPowerClock(bool powerCut, uint32_t unknownMs) {
  bool kept = !powerCut && savedInverse == ~savedMs;
  beforeBootMs = kept ? savedMs : powerCut ? 0 : unknownMs;
  savePowerClock();  // la valeur d'avant une coupure ne doit pas resservir au redémarrage suivant
  return kept;
}

// esp_timer et non millis(), qui repasse par zéro au bout de 49 jours
uint64_t msSincePowerOn() {
  return beforeBootMs + (uint64_t)esp_timer_get_time() / 1000;
}

void savePowerClock() {
  uint64_t ms = msSincePowerOn();
  savedMs = ms;
  savedInverse = ~ms;
}

time_t powerOnDate() {
  return isTimeSynced() ? time(nullptr) - (time_t)(msSincePowerOn() / 1000) : 0;
}

String formatTime(time_t t) {
  struct tm* timeinfo = localtime(&t);
  char buffer[25];
  strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", timeinfo);
  return String(buffer);
}

String getFormattedTime() {
  return formatTime(time(nullptr));
}

String getSimpleTime() {
  time_t now = time(nullptr);
  struct tm* timeinfo = localtime(&now);
  char buffer[10];
  strftime(buffer, sizeof(buffer), "%H:%M:%S", timeinfo);
  return String(buffer);
}

time_t getCurrentTimestamp() {
  return time(nullptr);
}
