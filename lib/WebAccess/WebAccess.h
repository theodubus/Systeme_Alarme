#ifndef WEBACCESS_H
#define WEBACCESS_H

// Qui entre sur la page de l'ESP32 (ADR-0014), sans Arduino ni serveur web : les mots de passe, la session que garde chaque
// téléphone, et le freinage des essais ratés.

#include <stddef.h>
#include <stdint.h>

#include <string>

struct WebPassword {
  const char* text;  // vide : n'ouvre rien
  bool homeOnly;     // n'ouvre que depuis le réseau local, et sa session aussi
};

const size_t SESSION_SECRET_BYTES = 32;

class WebAccess {
 public:
  typedef void (*RandomFn)(void* out, size_t size);  // imprévisible : du matériel, WiFi allumé
  typedef bool (*HmacFn)(const uint8_t* key, size_t keySize, const char* data, size_t size, uint8_t mac[32]);

  // Du plus large au plus étroit : le même texte écrit deux fois vaut comme le premier
  WebAccess(const WebPassword* passwords, size_t count, RandomFn random, HmacFn hmac);

  // La clé qui signe les sessions, la même après un redémarrage. Sans elle, rien ne s'ouvre
  void begin(const uint8_t secret[SESSION_SECRET_BYTES]);

  // Le jeton d'une nouvelle session, ou vide : ce mot de passe n'ouvre pas d'ici
  std::string login(const std::string& given, bool home) const;

  // Ce jeton est-il de nous, son mot de passe toujours valable, et d'ici ? L'ESP32 n'en garde aucune liste
  bool session(const std::string& token, bool home) const;

 private:
  bool sign(const std::string& nonce, const WebPassword& password, std::string& token) const;

  const WebPassword* passwords_;
  size_t count_;
  RandomFn random_;
  HmacFn hmac_;
  uint8_t secret_[SESSION_SECRET_BYTES];
  bool ready_;
};

// Sans constructeur ni valeur initiale : dans une mémoire que rien n'initialise, qu'un redémarrage sans coupure de courant
// garde. Sinon, faire redémarrer l'ESP32 rendrait des essais
struct LoginThrottleMemory {
  static const uint32_t ADDRESSES = 16;
  struct Bucket {
    uint32_t address;
    uint32_t fullAt;  // l'instant où tous ses essais seront revenus
  };
  Bucket all, byAddress[ADDRESSES];
  uint32_t check;  // somme de ce qui précède : fausse, le contenu n'est pas le nôtre
};

// Des essais en réserve, par adresse et en tout, qui reviennent avec le temps. Seuls les ratés comptent
class LoginThrottle {
 public:
  static const uint32_t ADDRESS_TRIES = 5, ADDRESS_PERIOD_S = 60;  // cinq, et un de plus par minute
  static const uint32_t ALL_TRIES = 30, ALL_PERIOD_S = 30;

  explicit LoginThrottle(LoginThrottleMemory& memory) : m_(memory) {}

  // L'heure est en secondes depuis la mise sous tension, gardée elle aussi à travers un redémarrage. Repartie de zéro, elle
  // rend le contenu incohérent : il s'efface, sinon plus personne n'entrerait
  void begin(uint32_t now);

  uint32_t wait(uint32_t address, uint32_t now) const;  // secondes à attendre avant un essai ; 0 : tout de suite
  void failed(uint32_t address, uint32_t now);

 private:
  LoginThrottleMemory::Bucket* find(uint32_t address) const;  // nul : aucun essai raté gardé d'elle
  uint32_t computeCheck() const;

  LoginThrottleMemory& m_;
};

#endif
