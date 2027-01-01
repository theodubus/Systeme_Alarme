#ifndef ALERTOUTPUT_H
#define ALERTOUTPUT_H

// Sortie d'alerte (LED, sirène…), commandée par le module Alarm (ADR-0002) : lui dit si l'alerte est
// en cours, le pilote seul connaît la broche et le rythme (clignotement, durée de sonnerie).

#include <stdint.h>

class AlertOutput {
 public:
  virtual ~AlertOutput() {}
  // active = alerte en cours ; nowMs = millis(). Appelée au démarrage puis à chaque tour de boucle,
  // même sans changement : le pilote en tire son rythme.
  virtual void update(bool active, uint32_t nowMs) = 0;
};

#endif
