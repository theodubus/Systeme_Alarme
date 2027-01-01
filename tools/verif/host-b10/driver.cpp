// Scénarios de redémarrage pour B10 (état restauré, stabilisation du PIR). Le banc atteint le module
// d'alarme comme le serveur web : par setupServer(), appelé au premier tour de loop() (WiFi simulé connecté).
#include "HttpServer.h"
#include "EventQueue.h"
#include "MqttLink.h"
#include "DetectionHistory.h"
#include "SDManager.h"
#include <Preferences.h>
#include <esp_attr.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <freertos/task.h>
#include <mbedtls/md.h>
#include <mqtt_client.h>
#include <ucontext.h>
#include <algorithm>
#include <climits>
#include <functional>
#include <memory>
#include <cstdlib>
#include <cstring>
unsigned long g_millis = 0; int g_pir = 0; int g_led = 0; SerialMock Serial;
std::map<std::string, uint32_t> g_nvs; int g_nvs_writes = 0; esp_reset_reason_t g_reason = ESP_RST_POWERON;
WdtMock g_wdt; CardMock g_card; MqttMock g_mqtt; bool bancWatched() { return g_wdt.last.count(xTaskGetCurrentTaskHandle()); }
std::map<int, unsigned long> g_state_at; unsigned long g_motion_at = ULONG_MAX, g_pir_blocks_ms = 0;
static time_t g_epoch = 0;             // heure réelle à l'instant zéro de l'horloge simulée ; 0 : pas encore réglée
extern "C" time_t time(time_t* out) noexcept { time_t t = g_epoch + g_millis / 1000; if (out) *out = t; return t; }
static unsigned long g_server_ms = 0;  // durée simulée du prochain passage dans le serveur web
static Alarm* g_alarm = nullptr; static String (*g_undated)() = nullptr;  // les événements sans date, tels que /history les rend
void setupWiFi() {} void handleWiFi() {} bool isWiFiConnected() { return true; }
void configTzTime(const char* tz, const char*) { setenv("TZ", tz, 1); tzset(); }
void setupServer(Alarm& a, String (*undated)()) { g_alarm = &a; g_undated = undated; }
static std::function<void()> g_request;  // ce que fait le prochain passage dans le serveur web, avant de bloquer

// Tâches : la boucle est le programme lui-même, chaque tâche créée une coroutine qui ne rend la main que dans simWait()
struct Reboot {};  // le watchdog coupe le tour là où il en est, comme sur l'ESP32
struct SimTask { ucontext_t ctx; std::vector<char> stack; TaskFunction_t fn = nullptr; void* arg = nullptr; unsigned long wake = 0; };
static SimTask g_loop, *g_current = &g_loop; static std::vector<std::unique_ptr<SimTask>> g_tasks; static UBaseType_t g_priority = 0, g_link_priority = 0;
TaskHandle_t xTaskGetCurrentTaskHandle() { return g_current; }
static void resume(SimTask* t) { g_current = t; swapcontext(&g_loop.ctx, &t->ctx); g_current = &g_loop; }
static void entry() { g_current->fn(g_current->arg); printf("  ECHEC une tache a rendu la main\n"); exit(1); }
void simWait(unsigned long ms) {
  if (g_current != &g_loop) { SimTask* t = g_current; t->wake = g_millis + ms; swapcontext(&t->ctx, &g_loop.ctx); return; }
  // À échéance égale, la boucle passe d'abord : la tâche de détection est réveillée juste après elle
  for (unsigned long until = g_millis + ms;;) {
    SimTask* next = nullptr;
    for (auto& t : g_tasks) if (t->wake < until && (!next || t->wake < next->wake)) next = t.get();
    g_millis = next ? next->wake : until;
    if (wdtExpired()) throw Reboot();
    if (!next) return;
    resume(next);
  }
}
TaskHandle_t xTaskCreateStaticPinnedToCore(TaskFunction_t fn, const char* name, uint32_t, void* arg, UBaseType_t priority,
                                           StackType_t*, StaticTask_t*, BaseType_t) {
  g_tasks.emplace_back(new SimTask); SimTask* t = g_tasks.back().get();
  t->stack.resize(256 * 1024); t->fn = fn; t->arg = arg;
  if (!strcmp(name, "detection")) g_priority = priority; else if (priority > g_link_priority) g_link_priority = priority;
  getcontext(&t->ctx); t->ctx.uc_stack.ss_sp = t->stack.data(); t->ctx.uc_stack.ss_size = t->stack.size();
  t->ctx.uc_link = nullptr; makecontext(&t->ctx, entry, 0);
  if (g_current == &g_loop) resume(t);  // plus prioritaire que son créateur : elle tourne aussitôt, jusqu'à sa première attente
  else t->wake = g_millis;              // créée par une autre tâche, à la prochaine attente de celle-ci
  return t;
}
void handleServerRequests() {
  auto request = std::move(g_request); g_request = nullptr; if (request) request();
  unsigned long ms = g_server_ms; g_server_ms = 0; simWait(ms);
}
void setup(); void loop();
static int fails = 0;
static const uint32_t ALERT_DELAY_MS = ENTRY_DELAY_DEFAULT_S * 1000;
static void runUntil(unsigned long t) { while (g_millis < t) loop(); }
static void expect(bool c, const char* what) { printf("  %s %s\n", c ? "OK  " : "ECHEC", what); if (!c) fails++; }
static void freeze(unsigned long ms) { g_server_ms = ms; try { loop(); } catch (Reboot&) {} }
static void boot() { setup(); loop(); if (!g_alarm) { printf("  ECHEC setupServer() non appele\n"); exit(1); } }
// Redémarrage : l'horloge repart de zéro, la NVS et la mémoire RTC restent
static void powerDown() { g_mqtt.reboot(); unsetenv("TZ"); tzset(); g_wdt = WdtMock(); g_tasks.clear(); g_millis = 0; g_motion_at = ULONG_MAX; }
static void reboot(esp_reset_reason_t why) { powerDown(); g_reason = why; boot(); }
static bool near(unsigned long t, unsigned long expected) { return t >= expected && t <= expected + 50; }  // un tour de détection
#define alarmState (g_alarm->state())
// Journal : l'heure est réglée et la carte présente ; l'événement attendu, et son instant sur l'horloge simulée
struct Entry { std::string event; unsigned long ms; };
static void startJournal(time_t epoch = 1797940800) {
  g_epoch = epoch; g_card.present = true; g_nvs["state"] = ARMED_CALM; g_reason = ESP_RST_SW; boot(); runUntil(10000);
}
// Le journal en RAM et celui de la carte (s'il y en a un) : ces événements, dans cet ordre, une fois chacun, à la seconde
static void expectJournal(const std::vector<Entry>& expected, time_t epoch = 0) {
  if (!epoch) epoch = g_epoch;
  std::vector<std::string> lines; std::string wanted, ram, card;
  for (auto& f : g_card.files) card += f.second;  // un fichier par jour, dans l'ordre des jours
  for (int i = 0; i < motionHistory.getCount(); i++) {
    DetectionEvent e = motionHistory.getEvent(i); ram += e.timestamp + ";" + e.event + ";" + std::to_string(e.rawTime) + "\n";
  }
  bool ok = motionHistory.getCount() == (int)expected.size();
  for (size_t i = 0; ok && i < expected.size(); i++) {
    DetectionEvent e = motionHistory.getEvent(i); time_t at = epoch + expected[i].ms / 1000;
    ok = e.event == expected[i].event && (e.rawTime == at || e.rawTime == (time_t)(epoch + (expected[i].ms + 50) / 1000));
  }
  expect(ok, "journal en RAM : chaque evenement une fois, dans l'ordre, a son heure");
  if (!ok) printf("%s", ram.c_str());
  if (!g_card.files.empty()) { expect(card == ram, "journal sur la carte : le meme"); if (card != ram) printf("%s", card.c_str()); }
}
static std::string undatedJSON(const char* event, unsigned long age) {
  return std::string("{\"ts\":\"\",\"e\":\"") + event + "\",\"t\":null,\"age\":" + std::to_string(age) + "}";
}
// Mise sous tension sans Internet, armée ; mouvement à 70 s, une fois le PIR stabilisé, donc alerte à 100 s
static void alertWithoutTime() {
  g_card.present = true; g_nvs["state"] = ARMED_CALM; g_reason = ESP_RST_POWERON; boot();
  g_motion_at = 70000; runUntil(75000); g_motion_at = ULONG_MAX; runUntil(120000);
}
// La liaison (ADR-0008) : ce que le broker a reçu, et un ordre signé comme le ferait le serveur
static std::string field(const std::string& json, const std::string& name) {
  size_t p = json.find("\"" + name + "\":"); if (p == std::string::npos) return "";
  p += name.size() + 3; bool text = json[p] == '"'; if (text) p++;
  return json.substr(p, json.find_first_of(text ? "\"" : ",}", p) - p);
}
static std::vector<std::string> received(const std::string& topic) {
  std::vector<std::string> out; for (auto& m : g_mqtt.received) if (m.topic == topic) out.push_back(m.payload); return out;
}
static std::string lastState(const char* name) { auto all = received("alarme/state"); return all.empty() ? "" : field(all.back(), name); }
static std::string signedOrder(const std::string& action) {
  uint8_t key[32], mac[32]; for (int i = 0; i < 32; i++) key[i] = i;  // MQTT_ORDER_KEY de mock-mqtt/MqttConfig.h
  std::string text = action + " " + lastState("challenge"); char hex[3];
  mbedtls_md_hmac(nullptr, key, 32, (const uint8_t*)text.data(), text.size(), mac); text += " ";
  for (uint8_t b : mac) { snprintf(hex, sizeof hex, "%02x", b); text += hex; }
  return text;
}
// Les événements reçus, une fois écartés les id déjà vus comme le fera le serveur : ceux-ci, dans l'ordre, à leur heure, rangs qui se suivent
static void expectReceived(const std::vector<Entry>& expected, const char* what, time_t epoch = 0) {
  if (!epoch) epoch = g_epoch;
  std::vector<std::string> ids, kept;
  for (auto& e : received("alarme/event")) if (std::find(ids.begin(), ids.end(), field(e, "id")) == ids.end()) { ids.push_back(field(e, "id")); kept.push_back(e); }
  bool ok = kept.size() == expected.size();
  for (size_t i = 0; ok && i < kept.size(); i++) {
    long late = atol(field(kept[i], "t").c_str()) - (long)(epoch + expected[i].ms / 1000);
    ok = field(kept[i], "e") == expected[i].event && late >= 0 && late <= 1 && ids[i] == ids[0].substr(0, 9) + std::to_string(i);
  }
  expect(ok, what); if (!ok) for (auto& e : received("alarme/event")) printf("%s\n", e.c_str());
}
int main(int argc, char** argv) {
  const char* sc = argv[1];
  setvbuf(stdout, nullptr, _IOLBF, 0);  // ce qui précède un arrêt brutal se lit quand même
  printf("Scenario %s\n", sc);
  memset(__start_rtc_noinit, 0xA5, __stop_rtc_noinit - __start_rtc_noinit);
  g_nvs["exit_s"] = 0;  // armée aussitôt : seuls les scénarios du délai de sortie (T-0014) en ont un
  if (!strcmp(sc, "premier-demarrage")) {
    g_reason = ESP_RST_POWERON; boot();
    expect(alarmState == DISARMED, "desarme au tout premier demarrage");
    expect(__stop_rtc_noinit - __start_rtc_noinit >= (long)(sizeof(EventQueueMemory) + 8), "file du journal et temps du PIR en memoire RTC");
    g_alarm->arm(g_millis);
    expect(alarmState == ARMED_CALM && g_nvs["state"] == ARMED_CALM, "armement sauvegarde en NVS");
  } else if (!strcmp(sc, "coupure-courant-arme")) {
    g_nvs["state"] = ARMED_CALM; g_reason = ESP_RST_POWERON; boot();
    expect(alarmState == ARMED_CALM, "reste arme apres coupure de courant");
    g_pir = 1; runUntil(30000);
    expect(alarmState == ARMED_CALM, "PIR ignore pendant la stabilisation (30 s)");
    runUntil(61000);
    expect(alarmState == MOTION_DETECTED && g_nvs["state"] == MOTION_DETECTED, "detection apres stabilisation, sauvegardee");
    runUntil(61000 + ALERT_DELAY_MS + 100);
    expect(alarmState == ALERT && g_nvs["state"] == ALERT, "alerte apres le delai d'entree, sauvegardee");
  } else if (!strcmp(sc, "crash-en-alerte")) {
    g_nvs["state"] = ALERT; g_reason = ESP_RST_PANIC; boot();
    expect(alarmState == ALERT, "alerte restauree apres crash");
    g_pir = 1; runUntil(1000);
    expect(alarmState == ALERT, "reste en alerte");
    g_alarm->disarm();
    expect(alarmState == DISARMED && g_nvs["state"] == DISARMED, "desarmement sauvegarde");
  } else if (!strcmp(sc, "reset-pendant-delai")) {
    g_nvs["state"] = MOTION_DETECTED; g_reason = ESP_RST_SW; g_millis = 0; boot();
    expect(alarmState == MOTION_DETECTED, "mouvement restaure");
    runUntil(ALERT_DELAY_MS - 1000);
    expect(alarmState == MOTION_DETECTED, "delai d'entree relance en entier (29 s : pas encore d'alerte)");
    runUntil(ALERT_DELAY_MS + 100);
    expect(alarmState == ALERT, "alerte a 30 s");
  } else if (!strcmp(sc, "reset-logiciel-arme")) {
    g_nvs["state"] = ARMED_CALM; g_reason = ESP_RST_TASK_WDT; boot();
    g_pir = 1; runUntil(200);
    expect(alarmState == MOTION_DETECTED, "pas de stabilisation apres un reset logiciel (PIR reste alimente)");
  } else if (!strcmp(sc, "led-eteinte-apres-alerte")) {
    // Désarmer, réarmer et un mouvement dans le même tour : la LED de l'alerte s'éteint quand même
    g_nvs["state"] = ALERT; g_reason = ESP_RST_SW; boot();
    while (!g_led) loop();
    g_alarm->disarm(); g_alarm->arm(g_millis); g_pir = 1; loop();
    expect(alarmState == MOTION_DETECTED && g_led == 0, "LED eteinte pendant le delai d'entree, meme juste apres une alerte");
    g_pir = 0;
  } else if (!strcmp(sc, "led-clignote-en-alerte")) {
    // Armé puis pendant le délai d'entrée : éteinte à chaque tour ; en alerte : change toutes les 300 ms
    g_nvs["state"] = ARMED_CALM; g_reason = ESP_RST_SW; boot();
    bool dark = true, blinks = true; int changes = 0;
    while (g_millis < 2000) { loop(); dark = dark && !g_led; }
    g_pir = 1;
    while (alarmState != ALERT) { loop(); if (alarmState != ALERT) dark = dark && !g_led; }
    expect(dark, "LED eteinte arme et pendant le delai d'entree");
    unsigned long from = g_millis;
    while (g_millis < from + 6000) {
      int before = g_led; unsigned long t = g_millis; loop();
      blinks = blinks && g_led == (int)((t / 300) % 2); changes += g_led != before;
    }
    expect(blinks && changes == 20, "LED clignote en alerte, 300 ms allumee, 300 ms eteinte");
    g_pir = 0;
  } else if (!strcmp(sc, "watchdog-tours-legitimes")) {
    // Durées d'ADR-0003 : carte absente au démarrage, puis un tour qui cumule un essai de carte et une page lente
    g_nvs["state"] = ARMED_CALM; g_reason = ESP_RST_SW; g_card.absentMs = 2900;
    setup();
    expect(bancWatched() && g_wdt.panic, "watchdog arme sur la boucle, avec redemarrage");
    expect(!wdtExpired(), "setup() sans carte : pas de redemarrage");
    expect(g_card.begins == 1 && g_card.watchedAtBegin, "un seul essai de carte dans setup(), deja sous watchdog (T-0008)");
    loop(); runUntil(g_millis + 120000);
    expect(!wdtExpired(), "2 min de boucle, un essai de carte toutes les 30 s : pas de redemarrage");
    for (int i = 0; i < 4; i++) { g_server_ms = 11000; loop(); }  // l'essai de carte tombe dans un de ces tours
    expect(!wdtExpired(), "poignee de main et page lentes (11 s), un essai de carte en plus : pas de redemarrage");
  } else if (!strcmp(sc, "boucle-figee-armee")) {
    g_nvs["state"] = ARMED_CALM; g_reason = ESP_RST_POWERON; boot();
    runUntil(61000); expect(!wdtExpired() && alarmState == ARMED_CALM, "arme, la boucle tourne");
    freeze(20000);
    expect(wdtExpired(), "un tour fige 20 s : le watchdog redemarre l'ESP32");
    g_pir = 0; reboot(ESP_RST_TASK_WDT);
    expect(alarmState == ARMED_CALM, "reste arme apres le redemarrage par le watchdog");
    g_pir = 1; runUntil(g_millis + 200);
    expect(alarmState == MOTION_DETECTED, "mouvement vu aussitot, sans stabilisation du PIR");
    g_pir = 0;
  } else if (!strcmp(sc, "carte-inseree-apres-demarrage")) {
    // 22 décembre 2026, 23 h 59 min 50 s UTC, soit le 23 à Paris : le fichier du jour suit l'heure locale
    g_nvs["state"] = DISARMED; g_reason = ESP_RST_POWERON; g_card.absentMs = 2900; g_epoch = 1797983990; boot();
    expect(g_card.begins == 1 && !SDManager::isSD_OK(), "sans carte, setup() n'essaie qu'une fois");
    g_card.present = true; runUntil(29000);
    expect(!SDManager::isSD_OK(), "carte inseree ensuite : pas encore vue avant les 30 s");
    runUntil(31000);
    expect(SDManager::isSD_OK() && g_card.begins == 2, "carte vue par checkSD() a 30 s");
    g_alarm->arm(g_millis); loop();
    std::string& day = g_card.files["/logs/2026-12/2026-12-23.txt"];
    expect(g_card.files.size() == 1 && day.find(";ALARM_ON;17979840") != std::string::npos, "armement ecrit sur la carte");
  } else if (!strcmp(sc, "reset-pendant-stabilisation")) {
    // Mise sous tension, boucle figée à 10 s, redémarrage par le watchdog à 30 s : il reste 30 s de stabilisation
    g_nvs["state"] = ARMED_CALM; g_reason = ESP_RST_POWERON; g_pir = 1; boot();
    runUntil(10000); freeze(60000);
    expect(wdtExpired() && alarmState == ARMED_CALM, "boucle figee pendant la stabilisation");
    reboot(ESP_RST_TASK_WDT);
    runUntil(28000);
    expect(alarmState == ARMED_CALM, "PIR encore ignore apres le redemarrage, le temps qu'il finisse");
    runUntil(31000);
    expect(alarmState == MOTION_DETECTED, "puis lu, sans repartir pour 60 s");
    // Coupure de courant : la mémoire RTC a pu garder la valeur d'avant, la stabilisation repart en entier
    g_nvs["state"] = ARMED_CALM; reboot(ESP_RST_BROWNOUT);
    runUntil(59000); expect(alarmState == ARMED_CALM, "coupure de courant : stabilisation de 60 s, en entier");
    runUntil(61000); expect(alarmState == MOTION_DETECTED, "PIR lu ensuite");
    // Coupure, puis setup() figé (carte SD) : la valeur d'avant la coupure ne doit pas resservir
    g_nvs["state"] = ARMED_CALM; powerDown(); g_reason = ESP_RST_BROWNOUT; setup();
    reboot(ESP_RST_TASK_WDT);
    runUntil(50000); expect(alarmState == ARMED_CALM, "coupure puis setup() fige : PIR encore ignore");
    g_pir = 0;
  } else if (!strcmp(sc, "serveur-web-bloque")) {
    // T-0010 : loop() bloquée 45 s par le serveur web (poignée de main TLS muette), un mouvement 5 s après
    startJournal();
    unsigned long t0 = g_millis; g_motion_at = t0 + 5000; freeze(45000);
    expect(near(g_state_at[MOTION_DETECTED], t0 + 5000), "mouvement vu pendant que le serveur web bloque");
    expect(near(g_state_at[ALERT], g_state_at[MOTION_DETECTED] + ALERT_DELAY_MS), "alerte au bout du delai d'entree, serveur toujours bloque");
    expect(g_led_on_at > t0 + 35000 && g_led_on_at < t0 + 45000, "la sortie d'alerte fonctionne pendant le blocage");
    expect(!wdtExpired() && g_priority > 1, "pas de redemarrage ; detection plus prioritaire que loop()");
    g_motion_at = ULONG_MAX; runUntil(g_millis + 5000);
    expectJournal({{"BOOT_SOFTWARE", 0}, {"MOTION_START", t0 + 5000}, {"ALERT_START", t0 + 35000}});
  } else if (!strcmp(sc, "carte-absente-bloque")) {
    // Un essai de carte de 2,9 s toutes les 30 s dans loop() : ni le mouvement ni l'alerte n'attendent sa fin
    startJournal(); g_card.present = false; g_card.absentMs = 2900;
    int before = g_card.begins; while (g_card.begins == before) { g_motion_at = g_millis + 500; loop(); }
    unsigned long try1 = g_card.beginAt, motion = g_state_at[MOTION_DETECTED];
    expect(motion >= try1 && motion < try1 + 2900, "mouvement vu pendant l'essai de carte");
    g_motion_at = ULONG_MAX; runUntil(motion + ALERT_DELAY_MS + 5000);
    expect(g_card.begins == before + 2 && g_card.beginAt < g_state_at[ALERT] && g_state_at[ALERT] < g_card.beginAt + 2900 &&
           near(g_state_at[ALERT], motion + ALERT_DELAY_MS), "alerte a l'heure, pendant l'essai suivant");
    g_card.files.clear(); expectJournal({{"BOOT_SOFTWARE", 0}, {"MOTION_START", motion}, {"ALERT_START", motion + ALERT_DELAY_MS}});
  } else if (!strcmp(sc, "mouvement-pendant-setup")) {
    g_nvs["state"] = ARMED_CALM; g_reason = ESP_RST_SW; g_card.absentMs = 2900; g_motion_at = 1000; boot();
    expect(near(g_state_at[MOTION_DETECTED], 1000), "mouvement vu pendant l'essai de carte de setup()");
  } else if (!strcmp(sc, "serveur-web-fige-sans-fin")) {
    // Figée pour de bon : l'alerte passe d'abord, puis le watchdog redémarre pour rendre la page web
    startJournal();
    unsigned long t0 = g_millis; g_motion_at = t0 + 15000; freeze(600000);
    unsigned long alert = g_state_at[ALERT], restart = g_millis; time_t epoch = g_epoch; g_epoch += g_millis / 1000;
    expect(near(alert, t0 + 15000 + ALERT_DELAY_MS), "pas de redemarrage pendant le delai d'entree : alerte a l'heure");
    expect(wdtExpired() && near(g_millis, alert + 20000), "redemarrage 20 s apres l'alerte");
    reboot(ESP_RST_TASK_WDT); runUntil(1000);
    expect(alarmState == ALERT && g_led_on_at > 0 && g_led_on_at <= 1000, "alerte reprise apres le redemarrage");
    // L'heure du système continue ; loop() n'a rien pu écrire avant : le journal reçoit tout après
    expectJournal({{"BOOT_SOFTWARE", 0}, {"MOTION_START", t0 + 15000}, {"ALERT_START", alert}, {"BOOT_WATCHDOG", restart}}, epoch);
    // Redémarrée pendant le délai d'entrée (coupure) : loop() figée n'est pas surveillée non plus avant l'alerte
    g_nvs["state"] = MOTION_DETECTED; reboot(ESP_RST_SW); freeze(25000);
    expect(!wdtExpired() && alarmState == MOTION_DETECTED, "delai d'entree restaure : pas de redemarrage non plus");
    // Désarmée pendant le délai, loop() est de nouveau surveillée
    g_alarm->disarm(); runUntil(g_millis + 100); unsigned long t1 = g_millis; freeze(600000);
    expect(wdtExpired() && near(g_millis, t1 + 20000), "delai d'entree fini : loop() figee 20 s redemarre de nouveau");
    reboot(ESP_RST_TASK_WDT);
  } else if (!strcmp(sc, "arme-puis-fige")) {
    // Le passage du serveur web qui arme se fige aussitôt pour de bon : l'armement atteint quand même le journal
    startJournal(); g_alarm->disarm(); loop(); time_t epoch = g_epoch; unsigned long off = g_millis - 50, on = 0;
    g_request = [&] { g_alarm->arm(g_millis); on = g_millis; }; freeze(600000); g_epoch += g_millis / 1000;
    expect(wdtExpired(), "loop() figee juste apres l'armement"); reboot(ESP_RST_TASK_WDT);
    expect(g_card.files.size() == 1, "le fichier du jour");
    std::string all = g_card.files.begin()->second;
    expect(alarmState == ARMED_CALM && all.find(";ALARM_ON;" + std::to_string(epoch + on / 1000)) != std::string::npos &&
           all.find(";ALARM_OFF;" + std::to_string(epoch + off / 1000)) != std::string::npos, "armement au journal apres le redemarrage, a son heure");
    expect(all.find("2026-12-22 13:00:") == 0 && all.find("12:00:") == std::string::npos, "en heure de Paris, meme avant le retour du WiFi");
    // Après une coupure de courant, la mémoire RTC n'est pas crue
    g_alarm->disarm(); powerDown(); g_reason = ESP_RST_POWERON; int n = motionHistory.getCount(); boot(); loop();
    expect(motionHistory.getCount() == n + 1 && motionHistory.getEvent(n).event == "BOOT_POWER", "coupure de courant : rien d'avant n'est rejoue");
  } else if (!strcmp(sc, "detection-figee")) {
    g_nvs["state"] = MOTION_DETECTED; g_reason = ESP_RST_SW; boot();
    unsigned long t0 = g_millis; g_pir_blocks_ms = 600000; bool rebooted = false;
    try { runUntil(t0 + 60000); } catch (Reboot&) { rebooted = true; }
    expect(rebooted && g_millis <= t0 + 20000 + 50, "detection figee 20 s : redemarrage, meme pendant le delai d'entree");
    reboot(ESP_RST_TASK_WDT);
  } else if (!strcmp(sc, "journal-ordre-et-dates")) {
    // Armer, désarmer et détecter dans un même passage du serveur web, qui bloque entre deux ; minuit passe pendant ce temps
    startJournal(1797980385);  // 22 décembre 2026, 23 h 59 min 45 s à Paris
    std::vector<Entry> expected = {{"BOOT_SOFTWARE", 0}}; auto note = [&](const char* e) { expected.push_back({e, g_millis}); };
    g_request = [&] {
      g_alarm->disarm(); note("ALARM_OFF"); simWait(1000);
      g_alarm->arm(g_millis); note("ALARM_ON"); g_motion_at = g_millis; simWait(2000);
      expected.push_back({"MOTION_START", g_state_at[MOTION_DETECTED]});
      g_alarm->disarm(); note("MOTION_STOP"); note("ALARM_OFF"); simWait(8000); g_motion_at = ULONG_MAX; simWait(1000);
      g_alarm->arm(g_millis); note("ALARM_ON"); g_motion_at = g_millis + 2000; expected.push_back({"MOTION_START", g_motion_at});
    };
    g_server_ms = 18000; try { runUntil(g_millis + 20000); } catch (Reboot&) { expect(false, "redemarrage inattendu"); }
    expectJournal(expected);
    std::string &before = g_card.files["/logs/2026-12/2026-12-22.txt"], &after = g_card.files["/logs/2026-12/2026-12-23.txt"];
    expect(before.find("2026-12-22 23:59:45;BOOT_SOFTWARE;1797980385\n2026-12-22 23:59:5") == 0 && after.find("2026-12-23 00:00:0") == 0, "chaque evenement dans le fichier de son jour");
    // Heure pas fiable (constat B2) : jamais d'événement daté de 1970
    g_epoch = 0; g_motion_at = ULONG_MAX; g_alarm->disarm(); loop(); bool dated1970 = false;
    for (int i = 0; i < motionHistory.getCount(); i++) { time_t t = motionHistory.getEvent(i).rawTime; dated1970 |= t && t < 1704067200; }
    expect(!dated1970 && g_card.files.size() == 2, "sans heure fiable, aucun evenement date de 1970");
  } else if (!strcmp(sc, "alerte-avant-l-heure")) {
    // T-0012 : l'heure n'arrive que 200 s après la mise sous tension, l'alerte est déjà partie
    const time_t epoch = 1797940800; alertWithoutTime();
    unsigned long motion = g_state_at[MOTION_DETECTED], alert = g_state_at[ALERT];
    expect(near(motion, 70000) && near(alert, 100000) && !motionHistory.getCount() && g_card.files.empty(), "avant l'heure : ni en RAM ni sur la carte");
    expect(g_undated() == undatedJSON("BOOT_POWER", 120) + "," + undatedJSON("MOTION_START", 50) + "," + undatedJSON("ALERT_START", 20), "visibles, sans date, avec leur age");
    runUntil(200000); g_epoch = epoch; g_alarm->disarm(); loop();
    expect(g_undated().empty(), "l'heure connue : plus rien n'attend");
    expectJournal({{"BOOT_POWER", 0}, {"MOTION_START", motion}, {"ALERT_START", alert}, {"ALARM_OFF", g_millis - 50}});
    runUntil(g_millis + 5000); expect(motionHistory.getCount() == 4, "une fois chacun");
  } else if (!strcmp(sc, "redemarrage-avant-l-heure")) {
    // Le watchdog redémarre entre l'alerte et l'heure, qui arrive pendant que loop() se fige : elle n'a rien pu dater
    const time_t epoch = 1797940800; alertWithoutTime();
    unsigned long motion = g_state_at[MOTION_DETECTED], alert = g_state_at[ALERT];
    freeze(600000); expect(wdtExpired(), "loop() figee avant l'heure"); unsigned long before = g_millis;
    reboot(ESP_RST_TASK_WDT); runUntil(10000);
    // Chaque redémarrage arrondit l'horloge au dernier tour de la détection : à une seconde près
    int ageB = -1, ageM = -1, ageA = -1; std::string kept = g_undated();
    sscanf(kept.c_str(), "{\"ts\":\"\",\"e\":\"BOOT_POWER\",\"t\":null,\"age\":%d},{\"ts\":\"\",\"e\":\"MOTION_START\",\"t\":null,\"age\":%d},{\"ts\":\"\",\"e\":\"ALERT_START\",\"t\":null,\"age\":%d}", &ageB, &ageM, &ageA);
    expect(abs(ageB - (int)((before + g_millis) / 1000)) <= 1 && abs(ageM - (int)((before + g_millis - motion) / 1000)) <= 1 && abs(ageA - (int)((before + g_millis - alert) / 1000)) <= 1,
           "gardes apres le redemarrage, leur age continue");
    g_request = [&] { simWait(5000); g_epoch = epoch + before / 1000; }; freeze(600000);
    expect(wdtExpired() && !motionHistory.getCount(), "loop() figee pendant que l'heure arrive"); unsigned long second = g_millis; g_epoch += g_millis / 1000;
    reboot(ESP_RST_TASK_WDT);
    const unsigned long at[] = {0, motion, alert, before, before + second}; const char* names[] = {"BOOT_POWER", "MOTION_START", "ALERT_START", "BOOT_WATCHDOG", "BOOT_WATCHDOG"};
    bool ok = motionHistory.getCount() == 5;
    for (int i = 0; ok && i < 5; i++) {
      DetectionEvent e = motionHistory.getEvent(i); ok = e.event == names[i] && labs((long)(e.rawTime - epoch) - (long)(at[i] / 1000)) <= 1;
    }
    expect(ok && g_undated().empty() && g_card.files.size() == 1, "dates apres le second redemarrage, a leur heure");
  } else if (!strcmp(sc, "heure-jamais-connue")) {
    // T-0012 : l'heure n'arrive jamais ; les événements restent, marqués, et les plus récents quand il y en a trop
    alertWithoutTime(); g_alarm->disarm(); loop();
    std::string kept = g_undated();
    expect(kept.find("ALERT_START\",\"t\":null") != std::string::npos && kept.find("ALARM_OFF\",\"t\":null") != std::string::npos, "alerte et desarmement gardes, sans date");
    for (uint32_t i = 0; i < EventQueueMemory::CAPACITY; i++) { if (i % 2) g_alarm->disarm(); else g_alarm->arm(g_millis); loop(); }
    kept = g_undated(); size_t n = 0; for (size_t p = 0; (p = kept.find("\"t\":null", p)) != std::string::npos; p++) n++;
    expect(n == EventQueueMemory::CAPACITY && kept.find("ALERT_START") == std::string::npos && kept.rfind("ALARM_OFF") > kept.rfind("ALARM_ON"), "trop nombreux : les plus recents restent");
    expect(!motionHistory.getCount() && g_card.files.empty(), "aucun date de 1970, ni en RAM ni sur la carte");
    // Au-delà des 49 jours où millis() repasse par zéro, sans jouer ces 60 jours : l'âge reste juste
    g_alarm->arm(g_millis); loop(); unsigned long now = g_millis; g_millis += 60UL * 86400000; kept = g_undated(); g_millis = now;
    std::string last = undatedJSON("ALARM_ON", 60 * 86400);
    expect(kept.size() > last.size() && !kept.compare(kept.size() - last.size(), last.size(), last), "60 jours sans heure : age juste");
    g_alarm->disarm(); powerDown(); g_reason = ESP_RST_POWERON; boot(); loop();
    expect(g_undated() == undatedJSON("BOOT_POWER", 0), "coupure de courant : rien d'avant ne se date plus, tout est oublie");
  } else if (!strcmp(sc, "redemarrages-et-leur-cause")) {
    // T-0020 : chaque cause que donne l'ESP32, au journal et chez le serveur, une fois, à l'instant du redémarrage
    struct { esp_reset_reason_t why; const char* event; } causes[] = {
      {ESP_RST_POWERON, "BOOT_POWER"}, {ESP_RST_BROWNOUT, "BOOT_BROWNOUT"}, {ESP_RST_TASK_WDT, "BOOT_WATCHDOG"}, {ESP_RST_INT_WDT, "BOOT_WATCHDOG"},
      {ESP_RST_WDT, "BOOT_WATCHDOG"}, {ESP_RST_PANIC, "BOOT_CRASH"}, {ESP_RST_SW, "BOOT_SOFTWARE"}, {ESP_RST_UNKNOWN, "BOOT_OTHER"}, {ESP_RST_DEEPSLEEP, "BOOT_OTHER"}};
    g_mqtt.broker = MqttMock::WORKING; g_epoch = 1797940800; g_nvs["state"] = DISARMED; g_reason = ESP_RST_SW; boot(); runUntil(3000);
    for (auto& c : causes) {
      int n = motionHistory.getCount(); g_mqtt.received.clear(); g_epoch += g_millis / 1000; reboot(c.why); runUntil(3000);
      DetectionEvent e = motionHistory.getEvent(n); auto sent = received("alarme/event");
      bool same = motionHistory.getCount() == n + 1 && e.event == c.event && e.rawTime == g_epoch;
      if (mqttLinkConfigured()) same = same && sent.size() == 1 && field(sent[0], "e") == c.event && field(sent[0], "t") == std::to_string(g_epoch);
      expect(same, (std::string("cause ") + std::to_string(c.why) + " : " + c.event).c_str());
    }
    // Sans heure, et un mouvement que la détection voit dès son premier tour : le redémarrage passe avant
    runUntil(70400); g_epoch = 0; g_nvs["state"] = ARMED_CALM; g_pir = 1; reboot(ESP_RST_PANIC); g_pir = 0; g_alarm->disarm(); loop();
    expect(g_undated() == undatedJSON("BOOT_CRASH", 0) + "," + undatedJSON("MOTION_START", 0) + "," + undatedJSON("MOTION_STOP", 0) + "," + undatedJSON("ALARM_OFF", 0),
           "sans heure : marque comme les autres, a sa place");
  } else if (!strcmp(sc, "delai-de-sortie")) {
    // T-0014 : première mise en service, aucun délai en NVS ; 30 s pour sortir, puis 30 s pour désarmer
    g_nvs.clear(); g_reason = ESP_RST_POWERON; boot();
    AlarmDelays d = g_alarm->delays(); expect(d.entryS == 30 && d.exitS == 30, "30 s chacun par defaut");
    runUntil(70000); unsigned long t0 = g_millis; g_alarm->arm(t0); g_pir = 1; runUntil(t0 + 29900);
    expect(alarmState == ARMING && g_nvs["state"] == ARMED_CALM && !g_state_at.count(MOTION_DETECTED), "mouvement pendant le delai de sortie : ignore ; deja armee en NVS");
    runUntil(t0 + 35000); unsigned long motion = g_state_at[MOTION_DETECTED]; g_pir = 0;
    expect(motion >= t0 + 30000 && motion <= t0 + 30100, "le mouvement dure apres ce delai : delai d'entree");
    runUntil(motion + 30100); expect(alarmState == ALERT && near(g_state_at[ALERT], motion + 30000), "alerte 30 s apres");
    // Réglés, les délais survivent à une coupure de courant ; hors bornes, ils sont refusés
    g_alarm->disarm(); expect(g_alarm->setDelays(45, 60) && !g_alarm->setDelays(5, 60), "un reglage accepte, puis un autre refuse, hors bornes");
    reboot(ESP_RST_POWERON); d = g_alarm->delays(); expect(d.entryS == 45 && d.exitS == 60, "delais regles gardes apres une coupure de courant");
    runUntil(70000); t0 = g_millis; g_alarm->arm(t0); g_motion_at = t0 + 65000; runUntil(t0 + 66000); g_motion_at = ULONG_MAX;
    motion = g_state_at[MOTION_DETECTED]; runUntil(motion + 45100);
    expect(near(motion, t0 + 65000) && near(g_state_at[ALERT], motion + 45000), "mouvement apres 60 s, alerte 45 s plus tard");
  } else if (!strcmp(sc, "redemarrage-pendant-delai-de-sortie")) {
    // Le téléphone arme puis perd le WiFi, loop() se fige : le délai de sortie finit, l'occupant sort, le redémarrage vient après
    g_nvs["exit_s"] = 60; g_reason = ESP_RST_SW; boot(); runUntil(5000); unsigned long t0 = g_millis;
    g_request = [&] { g_alarm->arm(t0); g_motion_at = t0 + 30000; simWait(40000); g_motion_at = ULONG_MAX; }; freeze(600000);
    expect(wdtExpired() && g_millis >= t0 + 80000 && g_millis <= t0 + 80100, "loop() figee : redemarrage 20 s apres la fin du delai, pas avant");
    expect(!g_state_at.count(MOTION_DETECTED), "l'occupant qui sort ne declenche rien");
    reboot(ESP_RST_TASK_WDT); expect(alarmState == ARMED_CALM, "armee apres le redemarrage");
    // Un plantage, lui, coupe court au délai : armée tout de suite, jamais désarmée ni repoussée
    g_alarm->disarm(); g_alarm->arm(g_millis); runUntil(10000); expect(alarmState == ARMING, "delai de sortie en cours");
    reboot(ESP_RST_PANIC); g_pir = 1; runUntil(200);
    expect(alarmState == MOTION_DETECTED, "plantage pendant le delai : armee aussitot, un mouvement compte"); g_pir = 0; g_alarm->disarm();
  } else if (!strcmp(sc, "traces-d-essai")) {
    // T-0016, firmware d'essais seulement : le PIR brut sur la console, stabilisation comprise, sans rien changer d'autre
    g_card.present = true; g_epoch = 1797940800; g_nvs["state"] = DISARMED; g_reason = ESP_RST_POWERON; boot();
    g_motion_at = 5000; runUntil(8000); g_motion_at = ULONG_MAX; runUntil(65000);
    std::string pir; size_t p = 0; while ((p = Serial.out.find("[PIR]", p)) != std::string::npos) { size_t end = Serial.out.find('\n', p); pir += Serial.out.substr(p, end + 1 - p); p = end; }
    expect(pir == "[PIR] repos a 0 ms\n[PIR] actif a 5000 ms\n[PIR] repos a 8000 ms\n", "chaque changement du PIR, a son instant depuis la mise sous tension");
    g_alarm->arm(g_millis); g_motion_at = 70000; runUntil(75000); g_motion_at = ULONG_MAX; g_alarm->disarm(); runUntil(80000);
    expect(Serial.out.find("[PIR] actif a 70000 ms\n") != std::string::npos, "de meme alarme armee");
    expectJournal({{"BOOT_POWER", 0}, {"ALARM_ON", 65000}, {"MOTION_START", 70000}, {"MOTION_STOP", 75000}, {"ALARM_OFF", 75000}});
  } else if (!strcmp(sc, "liaison-pas-reglee")) {
    // Sans MqttConfig.h : rien ne démarre, et le reste marche (les autres scénarios de ce firmware)
    startJournal(); g_alarm->disarm(); runUntil(20000);
    expect(!g_mqtt.started && !g_link_priority, "ni client MQTT, ni tache de liaison");
  } else if (!strcmp(sc, "liaison-broker-absent")) {
    // Chaque essai de connexion dure 10 s, verrou du client pris ; un mouvement, l'alerte, puis le broker arrive
    startJournal(); unsigned long t0 = g_millis, longest = 0; g_motion_at = t0 + 7000;
    while (g_millis < t0 + 60000) { unsigned long t = g_millis; loop(); longest = std::max(longest, g_millis - t); g_motion_at = g_state_at.count(MOTION_DETECTED) ? ULONG_MAX : g_motion_at; }
    expect(g_mqtt.started && g_mqtt.received.empty(), "le client essaie, le broker ne recoit rien");
    expect(near(g_state_at[MOTION_DETECTED], t0 + 7000) && near(g_state_at[ALERT], g_state_at[MOTION_DETECTED] + ALERT_DELAY_MS), "mouvement et alerte a l'heure, broker absent");
    expect(longest <= 60 && g_priority > g_link_priority && g_link_priority > 1, "loop() n'attend jamais le broker ; liaison sous la detection, au-dessus de loop()");
    g_mqtt.broker = MqttMock::WORKING; runUntil(g_millis + 20000);
    auto presence = received("alarme/presence");
    expect(presence.size() == 1 && presence[0] == "online" && g_mqtt.received[0].retain && std::string(g_mqtt.config.lwt_msg) == "offline" && g_mqtt.config.lwt_retain, "present des la connexion, absent annonce au broker");
    expect(lastState("state") == "ALERT" && lastState("t") == std::to_string(g_epoch + g_mqtt.received[1].at / 1000), "l'etat courant, date");
    expectReceived({{"BOOT_SOFTWARE", 0}, {"MOTION_START", g_state_at[MOTION_DETECTED]}, {"ALERT_START", g_state_at[ALERT]}}, "les evenements d'avant arrivent, dans l'ordre, a leur heure");
    expect(received("alarme/event").size() == 3, "une seule fois chacun");
  } else if (!strcmp(sc, "liaison-broker-lent-puis-muet")) {
    // Chaque publication bloque 10 s, puis plus aucun accusé pendant 70 s, connexion ouverte puis perdue
    g_mqtt.broker = MqttMock::WORKING; startJournal(); unsigned long t0 = g_millis; g_mqtt.writeMs = 10000;
    g_motion_at = t0 + 3000; runUntil(t0 + 4000); g_motion_at = ULONG_MAX; runUntil(t0 + 32000); g_mqtt.broker = MqttMock::MUTE; g_mqtt.writeMs = 0;
    runUntil(t0 + 100000); unsigned long motion = g_state_at[MOTION_DETECTED], alert = g_state_at[ALERT];
    expect(near(motion, t0 + 3000) && near(alert, motion + ALERT_DELAY_MS) && !wdtExpired(), "mouvement et alerte a l'heure, broker lent puis muet, sans redemarrage");
    g_alarm->disarm(); unsigned long off = g_millis; g_mqtt.broker = MqttMock::WORKING; runUntil(g_millis + 60000);
    expectReceived({{"BOOT_SOFTWARE", 0}, {"MOTION_START", motion}, {"ALERT_START", alert}, {"ALARM_OFF", off}}, "au retour, tout arrive, dans l'ordre, sans perte");
    expect(lastState("state") == "DISARMED", "et l'etat courant");
  } else if (!strcmp(sc, "liaison-ordre-boucle-figee")) {
    // Le serveur web fige loop() pendant le délai d'entrée : l'ordre signé désarme quand même
    g_mqtt.broker = MqttMock::WORKING; startJournal(); unsigned long t0 = g_millis; g_motion_at = t0 + 2000;
    std::string order; unsigned long done = 0;
    g_request = [&] {
      simWait(5000); g_motion_at = ULONG_MAX; order = signedOrder("DISARM"); g_mqtt.incoming.push_back(order);
      unsigned long t = g_millis; while (g_alarm->state() != DISARMED && g_millis < t + 5000) simWait(10);
      done = g_millis - t; simWait(4000);
      g_mqtt.incoming.push_back(signedOrder("ARM")); simWait(1000); g_mqtt.incoming.push_back(order);
    };
    g_server_ms = 8000; loop();
    expect(done > 0 && done <= 100, "loop() figee : desarme en moins de 100 ms");
    expect(alarmState == ARMED_CALM && lastState("state") == "CALM", "puis armee par un autre ordre, que l'ancien rejoue ne defait pas");
    auto replies = received("alarme/reply");
    expect(replies.size() == 3 && field(replies[0], "result") == "OK" && field(replies[1], "result") == "OK" && field(replies[2], "result") == "STALE", "chaque ordre a sa reponse");
    expect(!g_state_at.count(ALERT), "pas d'alerte"); runUntil(g_millis + 1000);
    expectJournal({{"BOOT_SOFTWARE", 0}, {"MOTION_START", t0 + 2000}, {"MOTION_STOP", t0 + 5000 + done}, {"ALARM_OFF", t0 + 5000 + done}, {"ALARM_ON", t0 + 9000 + done}});
  } else if (!strcmp(sc, "liaison-redemarrage")) {
    // Alerte sans broker, puis loop() figée : l'événement passe le redémarrage avec son id
    startJournal(); unsigned long t0 = g_millis; g_motion_at = t0 + 2000; runUntil(t0 + 3000); g_motion_at = ULONG_MAX; freeze(600000);
    unsigned long motion = g_state_at[MOTION_DETECTED], alert = g_state_at[ALERT], restart = g_millis; time_t epoch = g_epoch; g_epoch += g_millis / 1000;
    expect(wdtExpired(), "loop() figee : redemarrage"); g_mqtt.broker = MqttMock::WORKING; reboot(ESP_RST_TASK_WDT); runUntil(5000);
    expectReceived({{"BOOT_SOFTWARE", 0}, {"MOTION_START", motion}, {"ALERT_START", alert}, {"BOOT_WATCHDOG", restart}}, "envoyes apres le redemarrage, a leur heure", epoch);
    expect(lastState("state") == "ALERT", "l'alerte reprise se voit");
    std::string series = field(received("alarme/event")[0], "id").substr(0, 8); g_mqtt.received.clear();
    g_alarm->disarm(); runUntil(g_millis + 1000); expect(field(received("alarme/event").at(0), "id") == series + "-4", "les rangs continuent");
    g_mqtt.received.clear(); g_reason = ESP_RST_POWERON; reboot(ESP_RST_POWERON); g_alarm->arm(g_millis); runUntil(5000);
    auto after = received("alarme/event"); expect(after.size() == 2 && field(after[0], "e") == "BOOT_POWER" && field(after[0], "id").substr(0, 8) != series && field(after[0], "id").substr(8) == "-0", "coupure de courant : une autre serie");
    g_alarm->disarm();
  } else if (!strcmp(sc, "valeur-nvs-invalide")) {
    g_nvs["state"] = 42; g_reason = ESP_RST_POWERON; boot();
    expect(alarmState == DISARMED, "valeur NVS inconnue ignoree");
  }
  int w = g_nvs_writes; runUntil(g_millis + 5000);
  expect(g_nvs_writes == w, "aucune ecriture NVS sans changement d'etat (5 s de boucle)");
  return fails ? 1 : 0;
}
