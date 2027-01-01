// Le vrai lib/HttpServer/HttpServer.cpp sur le vrai module Alarm, ses routes appelées sans réseau (mock-http/) : ce que
// /state rend dans chaque état, délais compris (T-0014), ce que /arm et /disarm exigent, et qui entre (T-0022). La page lit
// les mêmes noms de champs (tools/verif/web/delais.js).
//   serveur sert : répond aux requêtes lues sur l'entrée standard, pour un vrai navigateur (tools/verif/web/connexion-esp32.js)
#include "HttpConfig.h"
#include "HttpServer.h"
#include <HTTPSServer.hpp>
#include <Preferences.h>
#include <SdFat.h>
#include <esp_attr.h>
#include <esp_task_wdt.h>
#include <cstring>
#include <iostream>
#include <sstream>
using namespace httpsserver;
unsigned long g_millis = 0; int g_pir = 0; int g_led = 0; SerialMock Serial; WdtMock g_wdt; CardMock g_card;
unsigned long g_motion_at = 0, g_pir_blocks_ms = 0;
std::map<std::string, uint32_t> g_nvs; int g_nvs_writes = 0; std::map<int, unsigned long> g_state_at;
bool bancWatched() { return false; }
void simWait(unsigned long ms) { g_millis += ms; }
TaskHandle_t xTaskGetCurrentTaskHandle() { return nullptr; }
void configTzTime(const char*, const char*) {}
struct Store : AlarmStore {
  uint8_t load(uint8_t fallback) override { return fallback; }
  void save(uint8_t) override {}
  AlarmDelays loadDelays(AlarmDelays) override { return {40, 60}; }
  void saveDelays(AlarmDelays) override {}
};
struct Output : AlertOutput { void update(bool, uint32_t) override {} };
static int fails = 0;
static void expect(bool c, const char* what) { printf("  %s %s\n", c ? "OK  " : "ECHEC", what); if (!c) fails++; }
static const IPAddress HOME = {{192, 168, 1, 20}}, NEIGHBOUR = {{192, 168, 1, 66}}, INTERNET = {{203, 0, 113, 7}};
static std::string g_cookie;  // celui du téléphone de l'occupant, connecté au début du banc
static HTTPRequest from(const IPAddress& ip, const std::string& cookie, bool action = false) {
  HTTPRequest req; req.ip = ip;
  if (!cookie.empty()) req.headers.all["Cookie"] = cookie;
  if (action) req.headers.all["X-Alarme"] = "1";
  return req;
}
static HTTPResponse call(const char* method, const char* path, HTTPRequest req = from(HOME, g_cookie)) { return HTTPSServer::last()->call(method, path, req); }
// Ce que fait la page de connexion ; rend le cookie, vide si elle n'a pas ouvert
static HTTPResponse tryPassword(const std::string& password, const IPAddress& ip) {
  HTTPRequest req = from(ip, "", true); char hex[3];
  for (unsigned char c : password) { snprintf(hex, sizeof(hex), "%02x", c); req.headers.all["X-Alarme-Password"] += hex; }
  return call("POST", "/login", req);
}
static std::string cookieOf(HTTPResponse res) { std::string c = res.headers["Set-Cookie"]; return c.substr(0, c.find(';')); }
static std::string login(const std::string& password, const IPAddress& ip) { return cookieOf(tryPassword(password, ip)); }
static bool sees(const std::string& cookie, const IPAddress& ip) { return call("GET", "/state", from(ip, cookie)).status == 200; }
static String noEvents() { return String(); }
static void expectState(const char* state, int countdown, const char* what) {
  std::string body = call("GET", "/state").body;
  std::string wanted = std::string("{\"state\":\"") + state + "\",\"countdown\":" + std::to_string(countdown) + ",\"entryDelay\":40,\"exitDelay\":60,\"time\":\"";
  expect(body.compare(0, wanted.size(), wanted) == 0 && body.size() > 2 && body.compare(body.size() - 2, 2, "\"}") == 0, what);
  if (body.compare(0, wanted.size(), wanted)) printf("    %s\n", body.c_str());
}

// T-0022, D-0040 : le mot de passe exigé même sur le réseau local
static void access(Alarm& alarm) {
  alarm.arm(g_millis); g_millis += 60000; alarm.update(false, g_millis);
  auto closed = [&](const std::string& cookie, const IPAddress& ip) {
    HTTPRequest req = from(ip, cookie, true);
    HTTPResponse root = call("GET", "/", req);
    return call("GET", "/state", req).status == 401 && call("GET", "/history", req).status == 401 && call("POST", "/arm", req).status == 401 &&
           call("POST", "/disarm", req).status == 401 && alarm.state() == ARMED_CALM && root.status == 200 &&
           root.body.find("id='password'") != std::string::npos && root.body.find("armbtn") == std::string::npos;
  };
  expect(closed("", HOME) && closed("", INTERNET), "sans mot de passe, meme a la maison : ni etat, ni historique, ni armer, ni desarmer ; la page est la connexion");
  expect(closed("__Host-alarme=", HOME) && closed("__Host-alarme=" + std::string(97, '0'), HOME), "un cookie invente : de meme");

  HTTPResponse wrong = tryPassword("un autre", HOME);
  expect(wrong.status == 401 && wrong.headers.count("Set-Cookie") == 0 && wrong.headers.count("WWW-Authenticate") == 0, "un mot de passe faux : refuse, sans fenetre du navigateur");
  HTTPRequest foreign = from(HOME, ""); foreign.headers.all["X-Alarme-Password"] = "61";
  expect(call("POST", "/login", foreign).status == 403, "sans l'en-tete X-Alarme, qu'un autre site ne peut pas ajouter : refuse");

  HTTPResponse entered = tryPassword(HTTP_PASSWORD, HOME);
  std::string set = entered.headers["Set-Cookie"];
  expect(entered.status == 200 && set.find("; Path=/; Max-Age=15552000; Secure; HttpOnly; SameSite=Strict") != std::string::npos, "le bon : un cookie de 180 jours, hors de portee de la page");
  std::string usual = cookieOf(entered);
  HTTPResponse page = call("GET", "/", from(HOME, "autre=1; " + usual));
  expect(page.body.find("armbtn") != std::string::npos && cookieOf(page) == usual && page.headers["Cache-Control"] == "no-store", "connecte : la page de l'alarme, et 180 jours de plus");
  expect(sees(usual, HOME) && sees(usual, INTERNET) && sees(login(HTTP_PASSWORD, INTERNET), INTERNET), "l'habituel ouvre de partout");
#ifdef HTTP_LOCAL_PASSWORD
  std::string simple = login(HTTP_LOCAL_PASSWORD, HOME);
  expect(sees(simple, HOME), "le simple ouvre de la maison");
  expect(login(HTTP_LOCAL_PASSWORD, INTERNET).empty() && !sees(simple, INTERNET), "pas d'Internet, ni par une session ouverte a la maison");
#else
  expect(login("", HOME).empty() && login("274613", HOME).empty(), "pas de mot de passe simple dans HttpConfig.h : seul l'habituel ouvre");
#endif

  // Assez loin pour que les essais d'avant soient revenus
  g_millis += 3600000; alarm.update(false, g_millis);
  unsigned long before = g_millis; int refused = 0;
  for (int i = 0; i < 5; i++) refused += tryPassword("un autre", NEIGHBOUR).status == 401;
  HTTPResponse braked = tryPassword(HTTP_PASSWORD, NEIGHBOUR);
  expect(refused == 5 && braked.status == 429 && braked.headers["Retry-After"] == "60" && cookieOf(braked).empty(), "cinq essais rates : le sixieme attend une minute, meme juste");
  expect(sees(usual, NEIGHBOUR) && !login(HTTP_PASSWORD, HOME).empty(), "une session ouverte n'attend pas, un autre appareil non plus");
  for (int i = 0; i < 300; i++) tryPassword("un autre", {{192, 168, 2, (uint8_t)i}});
  expect(tryPassword(HTTP_PASSWORD, HOME).status == 429 && g_millis == before, "des essais de partout : tous freines, sans jamais retenir loop()");
  setupServer(alarm, noEvents);  // un redémarrage : NVS et mémoire RTC gardées
  expect(tryPassword(HTTP_PASSWORD, NEIGHBOUR).status == 429, "un redemarrage ne rend pas d'essais");
  expect(call("POST", "/disarm", from(HOME, usual, true)).body == "OK" && alarm.state() == DISARMED, "redemarre, tous les essais epuises : un telephone connecte desarme sans rien retaper");
  g_millis += 60000; expect(!login(HTTP_PASSWORD, NEIGHBOUR).empty(), "une minute plus tard, un essai de plus");
  tryPassword("un autre", NEIGHBOUR);
  memset(__start_rtc_noinit, 0xA5, __stop_rtc_noinit - __start_rtc_noinit); setupServer(alarm, noEvents);
  expect(sees(usual, HOME) && !login(HTTP_PASSWORD, NEIGHBOUR).empty(), "coupure de courant : toujours connecte ; les essais, en memoire RTC, reviennent");
  Preferences::bytes().clear(); setupServer(alarm, noEvents);
  expect(!sees(usual, HOME), "memoire de l'ESP32 effacee : le mot de passe est redemande");
}

// Une requête par ligne, ses champs séparés par des tabulations : méthode, chemin, adresse finale en 192.168.1.x, X-Alarme,
// X-Alarme-Password, cookie. Ou « attend <ms> », « redemarre », « efface ». Rend une ligne, statut, Retry-After, Set-Cookie et taille, puis le corps
static int serve(Alarm& alarm) {
  std::string line;
  while (std::getline(std::cin, line)) {
    std::istringstream fields(line); std::string field[6];
    for (auto& f : field) std::getline(fields, f, '\t');
    HTTPResponse res;
    if (field[0] == "attend") g_millis += std::stoul(field[1]);
    else if (field[0] == "efface" || field[0] == "redemarre") {
      if (field[0] == "efface") Preferences::bytes().clear();
      setupServer(alarm, noEvents);
    } else {
      HTTPRequest req = from({{192, 168, 1, (uint8_t)std::stoul(field[2])}}, field[5]);
      if (!field[3].empty()) req.headers.all["X-Alarme"] = field[3];
      if (!field[4].empty()) req.headers.all["X-Alarme-Password"] = field[4];
      res = call(field[0].c_str(), field[1].substr(0, field[1].find('?')).c_str(), req);
    }
    alarm.update(false, g_millis);
    std::cout << res.status << '\t' << res.headers["Retry-After"] << '\t' << res.headers["Set-Cookie"] << '\t' << res.body.size() << '\n' << res.body << std::flush;
  }
  return 0;
}

int main(int argc, char**) {
  Store store; Output output; Alarm alarm(store, output, nullptr); alarm.begin(0);
  setupServer(alarm, noEvents);
  if (argc > 1) return serve(alarm);
  g_cookie = login(HTTP_PASSWORD, HOME);
  HTTPRequest ours = from(HOME, g_cookie, true);
  expect(HTTPSServer::last() && HTTPSServer::last()->started, "serveur demarre");
  expectState("DISARMED", 0, "/state desarme : les deux delais, aucun temps restant");
  expect(call("POST", "/arm").status == 403 && alarm.state() == DISARMED, "/arm sans l'en-tete X-Alarme : refuse");
  g_millis = 5000; expect(call("POST", "/arm", ours).body == "OK", "/arm");
  expectState("ARMING", 60, "/state pendant le delai de sortie : tout le temps reste");
  g_millis = 20000; alarm.update(true, g_millis); expectState("ARMING", 45, "puis ce qu'il en reste");
  g_millis = 65000; alarm.update(false, g_millis); expectState("CALM", 0, "/state arme");
  g_millis = 70000; alarm.update(true, g_millis);
  g_millis = 100000; alarm.update(false, g_millis); expectState("MOTION", 10, "/state pendant le delai d'entree");
  g_millis = 110000; alarm.update(false, g_millis); expectState("ALERT", 0, "/state en alerte");
  expect(call("POST", "/disarm").status == 403 && alarm.state() == ALERT, "/disarm sans l'en-tete X-Alarme : refuse");
  call("POST", "/disarm", ours); expectState("DISARMED", 0, "/disarm");
  HTTPRequest outside = from(INTERNET, "", true);
  expect(call("GET", "/state", outside).status == 401 && call("POST", "/arm", outside).status == 401 && alarm.state() == DISARMED,
         "hors du reseau local, sans mot de passe : ni etat ni armement");
  access(alarm);
  return fails ? 1 : 0;
}
