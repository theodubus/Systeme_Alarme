#include "WebAccess.h"

#include <string.h>

static const size_t NONCE_BYTES = 16, MAC_BYTES = 32;  // un jeton : <hasard>.<signature>, en hexadécimal

static std::string hex(const uint8_t* bytes, size_t size) {
  static const char DIGITS[] = "0123456789abcdef";
  std::string text;
  for (size_t i = 0; i < size; i++) {
    text += DIGITS[bytes[i] >> 4];
    text += DIGITS[bytes[i] & 15];
  }
  return text;
}

// La durée ne dépend que de ce que le visiteur a envoyé : elle ne lui dit rien de ce qui est attendu
static bool same(const std::string& given, const std::string& wanted) {
  uint8_t difference = given.size() != wanted.size();
  for (size_t i = 0; i < given.size(); i++) difference |= given[i] ^ (wanted.empty() ? 0 : wanted[i % wanted.size()]);
  return !difference;
}

WebAccess::WebAccess(const WebPassword* passwords, size_t count, RandomFn random, HmacFn hmac)
    : passwords_(passwords), count_(count), random_(random), hmac_(hmac), secret_(), ready_(false) {}

void WebAccess::begin(const uint8_t secret[SESSION_SECRET_BYTES]) {
  memcpy(secret_, secret, sizeof(secret_));
  ready_ = true;
}

// Le mot de passe est dans la signature : le changer périme ses sessions. Le hasard, de longueur fixe, le précède
bool WebAccess::sign(const std::string& nonce, const WebPassword& password, std::string& token) const {
  uint8_t mac[MAC_BYTES];
  std::string data = nonce + password.text;
  if (!hmac_(secret_, sizeof(secret_), data.data(), data.size(), mac)) return false;
  token = nonce + "." + hex(mac, sizeof(mac));
  return true;
}

std::string WebAccess::login(const std::string& given, bool home) const {
  std::string token;
  if (!ready_ || given.empty()) return token;
  for (size_t i = 0; i < count_; i++) {
    if (!same(given, passwords_[i].text) || (passwords_[i].homeOnly && !home)) continue;
    uint8_t nonce[NONCE_BYTES];
    random_(nonce, sizeof(nonce));
    if (!sign(hex(nonce, sizeof(nonce)), passwords_[i], token)) token.clear();
    break;
  }
  return token;
}

bool WebAccess::session(const std::string& token, bool home) const {
  if (!ready_) return false;
  for (size_t i = 0; i < count_; i++) {
    std::string expected;
    if (!passwords_[i].text[0] || (passwords_[i].homeOnly && !home)) continue;
    if (sign(token.substr(0, 2 * NONCE_BYTES), passwords_[i], expected) && same(token, expected)) return true;
  }
  return false;
}

// Ce qui manque à une réserve pleine, en secondes ; s'y ajoute une période par essai raté
static uint32_t missing(uint32_t fullAt, uint32_t now) { return fullAt > now ? fullAt - now : 0; }

static uint32_t waitFor(uint32_t fullAt, uint32_t now, uint32_t tries, uint32_t period) {
  uint32_t late = missing(fullAt, now), room = (tries - 1) * period;
  return late > room ? late - room : 0;
}

void LoginThrottle::begin(uint32_t now) {
  // Plus à attendre que tous les essais épuisés : une autre horloge a écrit ceci
  if (m_.check == computeCheck() && missing(m_.all.fullAt, now) <= ALL_TRIES * ALL_PERIOD_S) return;
  memset(&m_, 0, sizeof(m_));
  m_.check = computeCheck();
}

LoginThrottleMemory::Bucket* LoginThrottle::find(uint32_t address) const {
  for (auto& bucket : m_.byAddress) {
    if (bucket.address == address) return &bucket;
  }
  return nullptr;
}

uint32_t LoginThrottle::wait(uint32_t address, uint32_t now) const {
  const LoginThrottleMemory::Bucket* own = find(address);
  uint32_t mine = own ? waitFor(own->fullAt, now, ADDRESS_TRIES, ADDRESS_PERIOD_S) : 0;
  uint32_t all = waitFor(m_.all.fullAt, now, ALL_TRIES, ALL_PERIOD_S);
  return mine > all ? mine : all;
}

void LoginThrottle::failed(uint32_t address, uint32_t now) {
  LoginThrottleMemory::Bucket* own = find(address);
  if (!own) {  // la place de qui a le moins à attendre, le plus souvent plus rien ; la réserve commune, elle, compte tout le monde
    own = &m_.byAddress[0];
    for (auto& bucket : m_.byAddress) {
      if (bucket.fullAt < own->fullAt) own = &bucket;
    }
    own->address = address;
    own->fullAt = 0;
  }
  own->fullAt = now + missing(own->fullAt, now) + ADDRESS_PERIOD_S;
  m_.all.fullAt = now + missing(m_.all.fullAt, now) + ALL_PERIOD_S;
  m_.check = computeCheck();
}

// FNV-1a, comme EventQueue : un contenu quelconque n'a pas la bonne somme
uint32_t LoginThrottle::computeCheck() const {
  const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&m_);
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < offsetof(LoginThrottleMemory, check); i++) h = (h ^ bytes[i]) * 16777619u;
  return h;
}
