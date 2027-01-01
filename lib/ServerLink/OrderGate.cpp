#include "OrderGate.h"

#include <string.h>

static int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

static bool fromHex(const char* hex, size_t digits, uint8_t* out) {
  for (size_t i = 0; i < digits; i++) {
    int v = hexValue(hex[i]);
    if (v < 0) return false;
    if (i % 2) out[i / 2] |= v;
    else out[i / 2] = v << 4;
  }
  return true;
}

const char* orderResultCode(OrderResult r) {
  switch (r) {
    case ORDER_OK:        return "OK";
    case ORDER_STALE:     return "STALE";
    case ORDER_SIGNATURE: return "SIGNATURE";
    case ORDER_ACTION:    return "ACTION";
    case ORDER_DISABLED:  return "DISABLED";
    case ORDER_BOUNDS:    return "BOUNDS";
    default:              return "FORMAT";
  }
}

OrderGate::OrderGate(const char* keyHex, RandomFn random, HmacFn hmac)
    : random_(random), hmac_(hmac), key_(), challenge_(), issuedMs_(0) {
  enabled_ = strlen(keyHex) == 2 * ORDER_KEY_BYTES && fromHex(keyHex, 2 * ORDER_KEY_BYTES, key_);
}

void OrderGate::renew(uint32_t nowMs) {
  static const char DIGITS[] = "0123456789abcdef";
  uint8_t bytes[CHALLENGE_HEX / 2];
  random_(bytes, sizeof(bytes));
  for (size_t i = 0; i < CHALLENGE_HEX; i++) challenge_[i] = DIGITS[i % 2 ? bytes[i / 2] & 15 : bytes[i / 2] >> 4];
  challenge_[CHALLENGE_HEX] = 0;
  issuedMs_ = nowMs;
}

OrderResult OrderGate::check(const char* text, size_t size, uint32_t nowMs, Order& out) const {
  memset(&out, 0, sizeof(out));
  if (!enabled_) return ORDER_DISABLED;

  // `<ACTION> <défi> <signature>` : les deux derniers champs ont une longueur fixe, l'action est tout ce qui reste
  const size_t tail = 1 + CHALLENGE_HEX + 1 + SIGNATURE_HEX;
  if (size <= tail || size > ORDER_MAX) return ORDER_FORMAT;
  const size_t actionSize = size - tail;
  const char* challenge = text + actionSize + 1;
  const char* signature = challenge + CHALLENGE_HEX + 1;
  uint8_t given[SIGNATURE_HEX / 2], unused[CHALLENGE_HEX / 2];
  if (challenge[-1] != ' ' || signature[-1] != ' ' || !fromHex(challenge, CHALLENGE_HEX, unused) ||
      !fromHex(signature, SIGNATURE_HEX, given)) return ORDER_FORMAT;
  for (size_t i = 0; i < actionSize; i++) {
    if (text[i] < ' ' || text[i] > '~') return ORDER_FORMAT;
  }
  memcpy(out.action, text, actionSize);
  memcpy(out.signature, signature, SIGNATURE_HEX);

  uint8_t expected[SIGNATURE_HEX / 2];
  if (!hmac_(key_, sizeof(key_), text, size - 1 - SIGNATURE_HEX, expected)) return ORDER_SIGNATURE;
  uint8_t difference = 0;  // comparaison entière : sa durée ne dit pas combien d'octets sont justes
  for (size_t i = 0; i < sizeof(expected); i++) difference |= expected[i] ^ given[i];
  if (difference) return ORDER_SIGNATURE;

  return !expired(nowMs) && !memcmp(challenge, challenge_, CHALLENGE_HEX) ? ORDER_OK : ORDER_STALE;
}
