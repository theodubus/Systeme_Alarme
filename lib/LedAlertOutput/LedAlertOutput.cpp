#include "LedAlertOutput.h"
#include <Arduino.h>

// Durée de chaque phase, allumée puis éteinte
static const uint32_t BLINK_PHASE_MS = 300;

void LedAlertOutput::begin() {
  pinMode(pin_, OUTPUT);
  digitalWrite(pin_, LOW);
}

void LedAlertOutput::update(bool active, uint32_t nowMs) {
  digitalWrite(pin_, active && (nowMs / BLINK_PHASE_MS) % 2 ? HIGH : LOW);
}
