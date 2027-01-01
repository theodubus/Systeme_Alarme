#ifndef ORDERGATE_H
#define ORDERGATE_H

// Vérifie qu'un ordre reçu du réseau vient de qui a la clé, et qu'il est neuf (ADR-0008). Sans Arduino.
//
// L'ordre : `<ACTION> <défi> <signature>`, la signature étant le HMAC-SHA256, en hexadécimal minuscule, de tout ce qui
// précède la dernière espace. Le défi, tiré au hasard ici, ne sert qu'une fois et ne vaut que 20 s : ni le broker, ni qui
// a écouté, ne peuvent rejouer un ordre ou le garder pour plus tard.

#include <stddef.h>
#include <stdint.h>

const uint32_t CHALLENGE_LIFETIME_MS = 20000;
const size_t ORDER_MAX = 160;         // plus long, un ordre est refusé
const size_t CHALLENGE_HEX = 32, SIGNATURE_HEX = 64, ORDER_KEY_BYTES = 32;

enum OrderResult : uint8_t {
  ORDER_OK,
  ORDER_STALE,      // bien signé, mais le défi a servi ou expiré : à refaire avec le défi courant
  ORDER_SIGNATURE,  // pas signé par la clé
  ORDER_FORMAT,
  ORDER_ACTION,     // bien signé et neuf, mais inconnu de ce firmware
  ORDER_DISABLED,   // pas de clé dans l'ESP32
  ORDER_BOUNDS      // bien signé et neuf, mais une valeur que l'alarme refuse
};
const char* orderResultCode(OrderResult r);  // OK, STALE, SIGNATURE, FORMAT, ACTION, DISABLED, BOUNDS

struct Order {
  char action[ORDER_MAX];
  char signature[SIGNATURE_HEX + 1];  // vide si l'ordre est mal formé
};

class OrderGate {
 public:
  typedef void (*RandomFn)(void* out, size_t size);  // imprévisible : du matériel, WiFi allumé
  typedef bool (*HmacFn)(const uint8_t* key, size_t keySize, const char* data, size_t size, uint8_t mac[32]);

  // Une clé qui n'est pas faite de 64 chiffres hexadécimaux : aucun ordre n'est accepté
  OrderGate(const char* keyHex, RandomFn random, HmacFn hmac);
  bool enabled() const { return enabled_; }

  void renew(uint32_t nowMs);  // nouveau défi ; l'ancien ne vaut plus rien
  bool expired(uint32_t nowMs) const { return nowMs - issuedMs_ >= CHALLENGE_LIFETIME_MS; }
  const char* challenge() const { return challenge_; }  // vide avant le premier renew()

  // Ne consomme pas le défi : à l'appelant de renew() dès l'ordre accepté. Un ordre refusé ne le change pas, sinon
  // n'importe qui empêcherait de désarmer
  OrderResult check(const char* text, size_t size, uint32_t nowMs, Order& out) const;

 private:
  RandomFn random_;
  HmacFn hmac_;
  uint8_t key_[ORDER_KEY_BYTES];
  bool enabled_;
  char challenge_[CHALLENGE_HEX + 1];
  uint32_t issuedMs_;
};

#endif
