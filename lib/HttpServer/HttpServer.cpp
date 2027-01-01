#include "HttpServer.h"
#include "HttpConfig.h"
#include "cert.h"
#include "TimeManager.h"
#include "DetectionHistory.h"
#include "SDManager.h"
#include "WebAccess.h"
#include "page.h"

#include <HTTPSServer.hpp>
#include <SSLCert.hpp>
#include <HTTPRequest.hpp>
#include <HTTPResponse.hpp>
#include <Preferences.h>
#include <esp_attr.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <lwip/sockets.h>
#include <mbedtls/md.h>
#include <string.h>

using namespace httpsserver;

// Le module d'alarme, donné par setupServer() : seul accès à l'état (ADR-0001)
static Alarm* alarmCore = nullptr;
static String (*undatedEventsJSON)() = nullptr;

static SSLCert*     sslCert      = nullptr;
static HTTPSServer* secureServer = nullptr;

// Absent d'un HttpConfig.h plus ancien : pas de mot de passe simple
#ifndef HTTP_LOCAL_PASSWORD
#define HTTP_LOCAL_PASSWORD ""
#endif
static_assert(sizeof(HTTP_LOCAL_PASSWORD) == 1 || sizeof(HTTP_LOCAL_PASSWORD) > 6,
              "HTTP_LOCAL_PASSWORD (HttpConfig.h) : 6 caracteres au moins, ou vide");
// En hexadécimal dans un en-tête, que la librairie borne à 384 octets
static_assert(sizeof(HTTP_PASSWORD) <= 161 && sizeof(HTTP_LOCAL_PASSWORD) <= 161, "HttpConfig.h : un mot de passe fait 160 octets au plus");

// Qui entre (ADR-0014). En ajouter un : une ligne ici
static const WebPassword PASSWORDS[] = {
  {HTTP_PASSWORD, false},
  {HTTP_LOCAL_PASSWORD, true},
};
static const char COOKIE[] = "__Host-alarme=";  // __Host- : lié à cette adresse, en HTTPS seulement
static const char COOKIE_LIFE[] = "; Path=/; Max-Age=15552000; Secure; HttpOnly; SameSite=Strict";  // 180 jours

static void hardwareRandom(void* out, size_t size) { esp_fill_random(out, size); }

static bool hmacSha256(const uint8_t* key, size_t keySize, const char* data, size_t size, uint8_t mac[32]) {
  return mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), key, keySize,
                         reinterpret_cast<const uint8_t*>(data), size, mac) == 0;
}

static WebAccess webAccess(PASSWORDS, sizeof(PASSWORDS) / sizeof(PASSWORDS[0]), hardwareRandom, hmacSha256);
RTC_NOINIT_ATTR static LoginThrottleMemory failedLoginsMemory;
static LoginThrottle failedLogins(failedLoginsMemory);

// La clé des sessions, tirée au premier démarrage : en NVS, elle garde les téléphones connectés à travers un redémarrage
static void loadSessionSecret() {
  uint8_t secret[SESSION_SECRET_BYTES];
  Preferences prefs;
  prefs.begin("web", false);
  if (prefs.getBytes("secret", secret, sizeof(secret)) != sizeof(secret)) {
    hardwareRandom(secret, sizeof(secret));
    if (prefs.putBytes("secret", secret, sizeof(secret)) != sizeof(secret))
      Serial.println("[Serveur] Cle des sessions pas gardee : au redemarrage, le mot de passe sera redemande");
  }
  prefs.end();
  webAccess.begin(secret);
}

static uint32_t secondsSincePowerOn() { return msSincePowerOn() / 1000; }

static bool isLocalConnection(HTTPRequest* req) {
  IPAddress ip = req->getClientIP();
  return (ip[0] == 192 && ip[1] == 168);
}

// Le jeton de la requête s'il ouvre d'ici, sinon vide
static std::string validSession(HTTPRequest* req) {
  std::string cookies = "; " + req->getHeader("Cookie");
  size_t at = cookies.find(std::string("; ") + COOKIE);
  if (at == std::string::npos) return "";
  at += 2 + strlen(COOKIE);
  std::string token = cookies.substr(at, cookies.find(';', at) - at);
  return webAccess.session(token, isLocalConnection(req)) ? token : "";
}

static void keepSession(HTTPResponse* res, const std::string& token) { res->setHeader("Set-Cookie", COOKIE + token + COOKIE_LIFE); }

static void refuse(HTTPResponse* res, int status, const char* text) {
  res->setStatusCode(status);
  res->setHeader("Content-Type", "text/plain");
  res->print(text);
}

// Même depuis le réseau local (ADR-0014)
static bool checkSession(HTTPRequest* req, HTTPResponse* res) {
  if (!validSession(req).empty()) return true;
  refuse(res, 401, "Unauthorized");
  return false;
}

static std::string fromHex(const std::string& hex) {
  std::string bytes;
  for (size_t i = 0; i + 1 < hex.size(); i += 2) bytes += (char)strtol(hex.substr(i, 2).c_str(), nullptr, 16);
  return bytes;
}

// Anti-CSRF pour les actions : exige l'en-tête X-Alarme. Une page web tierce ne peut pas
// l'ajouter sans requête préalable CORS (OPTIONS), que ce serveur ne satisfait pas ;
// un formulaire HTML ne peut pas l'envoyer du tout.
static bool checkActionHeader(HTTPRequest* req, HTTPResponse* res) {
  if (!req->getHeader("X-Alarme").empty()) return true;
  refuse(res, 403, "Forbidden");
  return false;
}

void setupServer(Alarm& alarm, String (*undatedEvents)()) {
  alarmCore    = &alarm;
  undatedEventsJSON = undatedEvents;
  loadSessionSecret();
  failedLogins.begin(secondsSincePowerOn());
  sslCert      = new SSLCert(CERT_DER, CERT_DER_LEN, KEY_DER, KEY_DER_LEN);
  secureServer = new HTTPSServer(sslCert, 443, 4);

  // La même adresse rend la connexion ou l'alarme : le navigateur n'en garde aucune
  auto* nodeRoot = new ResourceNode("/", "GET", [](HTTPRequest* req, HTTPResponse* res) {
    std::string token = validSession(req);
    if (!token.empty()) keepSession(res, token);  // 180 jours de plus
    res->setHeader("Content-Type", "text/html");
    res->setHeader("Cache-Control", "no-store");
    res->print(reinterpret_cast<const char*>(token.empty() ? LOGIN_HTML : INDEX_HTML));
  });

  // Le mot de passe vient dans un en-tête, arrivé avec la requête : attendre un corps qui ne viendrait pas retiendrait loop()
  auto* nodeLogin = new ResourceNode("/login", "POST", [](HTTPRequest* req, HTTPResponse* res) {
    if (!checkActionHeader(req, res)) return;
    IPAddress address = req->getClientIP();
    uint32_t now = secondsSincePowerOn();
    if (uint32_t wait = failedLogins.wait(address, now)) {
      res->setHeader("Retry-After", String(wait).c_str());
      return refuse(res, 429, "Too Many Requests");
    }
    std::string token = webAccess.login(fromHex(req->getHeader("X-Alarme-Password")), isLocalConnection(req));
    if (token.empty()) {
      failedLogins.failed(address, now);
      Serial.printf("[Serveur] Mot de passe faux, depuis %s\n", address.toString().c_str());
      return refuse(res, 401, "Unauthorized");
    }
    keepSession(res, token);
    res->setHeader("Content-Type", "text/plain");
    res->print("OK");
  });

  auto* nodeState = new ResourceNode("/state", "GET", [](HTTPRequest* req, HTTPResponse* res) {
    if (!checkSession(req, res)) return;
    int cd = alarmCore->countdownSeconds(millis());
    AlarmDelays delays = alarmCore->delays();
    String json = "{\"state\":\"" + String(alarmStateCode(alarmCore->state())) + "\""
                + ",\"countdown\":" + String(cd)
                + ",\"entryDelay\":" + String(delays.entryS)
                + ",\"exitDelay\":" + String(delays.exitS)
                + ",\"time\":\"" + getFormattedTime() + "\"}";
    res->setHeader("Content-Type", "application/json");
    res->print(json.c_str());
  });

  auto* nodeHistory = new ResourceNode("/history", "GET", [](HTTPRequest* req, HTTPResponse* res) {
    if (!checkSession(req, res)) return;
    std::string from, to;
    req->getParams()->getQueryParameter("from", from);
    req->getParams()->getQueryParameter("to",   to);

    res->setHeader("Content-Type", "application/json");
    // Désactive keep-alive : la lib bufferise sinon (HTTPS_KEEPALIVE_CACHESIZE=1400)
    // ce qui crashe sur les réponses streamées plus grandes que 1400 octets
    res->setHeader("Connection", "close");

    bool first = true;
    auto add = [&](const String& events) {
      if (events.isEmpty()) return;
      if (!first) res->print(",");
      first = false;
      res->print(events.c_str());
    };

    res->print("[");
    bool ranged = !from.empty() || !to.empty();
    if (ranged && SDManager::isSD_OK() && SDManager::openForReading(from.c_str(), to.c_str())) {
      String ts, ev; long t;
      while (SDManager::readNextEvent(ts, ev, t)) {
        // Une longue période se lit et s'envoie en plus d'un délai de watchdog : tant que ça avance, la boucle
        // n'est pas figée ; un client qui ne lit plus bloque print() et laisse le watchdog agir (ADR-0003)
        esp_task_wdt_reset();
        add("{\"ts\":\"" + ts + "\",\"e\":\"" + ev + "\",\"t\":" + String(t) + "}");
      }
      SDManager::closeReader();
    } else {
      add(motionHistory.getHistoryJSON());
    }
    add(undatedEventsJSON());  // ni en RAM ni sur la carte : ils y entrent avec leur date
    res->print("]");
  });

  auto* nodeArm = new ResourceNode("/arm", "POST", [](HTTPRequest* req, HTTPResponse* res) {
    if (!checkSession(req, res)) return;
    if (!checkActionHeader(req, res)) return;
    alarmCore->arm(millis());
    res->setHeader("Content-Type", "text/plain");
    res->print("OK");
  });

  auto* nodeDisarm = new ResourceNode("/disarm", "POST", [](HTTPRequest* req, HTTPResponse* res) {
    if (!checkSession(req, res)) return;
    if (!checkActionHeader(req, res)) return;
    alarmCore->disarm();
    res->setHeader("Content-Type", "text/plain");
    res->print("OK");
  });

  auto* nodeFavicon = new ResourceNode("/favicon.ico", "GET", [](HTTPRequest* req, HTTPResponse* res) {
    res->setStatusCode(204);
  });

  auto* nodeNotFound = new ResourceNode("", "GET", [](HTTPRequest* req, HTTPResponse* res) {
    refuse(res, 404, "Not found");
  });

  secureServer->registerNode(nodeRoot);
  secureServer->registerNode(nodeLogin);
  secureServer->registerNode(nodeState);
  secureServer->registerNode(nodeHistory);
  secureServer->registerNode(nodeArm);
  secureServer->registerNode(nodeDisarm);
  secureServer->registerNode(nodeFavicon);
  secureServer->setDefaultNode(nodeNotFound);

  secureServer->start();
  Serial.println("[Serveur] HTTPS demarre sur port 443");
}

void handleServerRequests() {
  if (secureServer) secureServer->loop();

#ifdef ALARME_DEBUG_HEAP
  // Diagnostic mémoire, désactivé par défaut :
  // ajouter -DALARME_DEBUG_HEAP aux build_flags de platformio.ini pour l'activer
  static unsigned long lastHeapLog = 0;
  if (millis() - lastHeapLog > 5000) {
    lastHeapLog = millis();
    Serial.printf("[Heap] free=%u min=%u largest=%u\n",
                  ESP.getFreeHeap(), ESP.getMinFreeHeap(), ESP.getMaxAllocHeap());
  }
#endif
}
