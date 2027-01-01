#ifndef LEDALERTOUTPUT_H
#define LEDALERTOUTPUT_H

// Pilote LED de la sortie d'alerte, en attendant la sirène : clignote en alerte, éteinte sinon

#include "AlertOutput.h"

class LedAlertOutput : public AlertOutput {
 public:
  explicit LedAlertOutput(uint8_t pin) : pin_(pin) {}

  void begin();  // broche en sortie, LED éteinte ; avant Alarm::begin(), qui commande déjà la sortie
  void update(bool active, uint32_t nowMs) override;

 private:
  const uint8_t pin_;
};

#endif
