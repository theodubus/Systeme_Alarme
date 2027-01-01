// L'ESP32 simulé : le vrai src/main.cpp et ses modules, avec le vrai client MQTT et le vrai TLS d'ESP-IDF, en temps réel.
// Ne sont simulés que l'Arduino (../host-b10/mock), FreeRTOS (shim/), le serveur web et le WiFi, toujours connecté.
// Armement sans délai de sortie, 10 s de délai d'entrée ; ALARME_NEUF garde ceux du firmware, comme à son premier démarrage. Se commande par l'entrée standard, une commande par ligne :
//   pir 0|1        ce que voit le capteur
//   arme           arme sur place, comme la page de l'ESP32
//   fige <ms>      loop() se bloque, comme sur une connexion muette
//   etat           écrit « ETAT <état> <millisecondes depuis le démarrage> »
//   redemarre <n>  redémarre sans coupure de courant, pour la cause n d'esp_reset_reason_t : la mémoire RTC et la NVS restent
#include "HttpServer.h"
#include <Preferences.h>
#include <SdFat.h>
#include <esp_attr.h>
#include <esp_timer.h>
#include <fcntl.h>
#include <unistd.h>
#include <atomic>
#include <fstream>
#include <iostream>
#include <thread>
unsigned long g_millis = 0, g_motion_at = -1UL, g_pir_blocks_ms = 0; int g_pir = 0, g_led = 0, g_nvs_writes = 0;
SerialMock Serial; CardMock g_card; std::map<std::string, uint32_t> g_nvs; std::map<int, unsigned long> g_state_at;
bool bancWatched() { return false; }
void simWait(unsigned long ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
void setupWiFi() {} void handleWiFi() {} bool isWiFiConnected() { return true; }
void configTzTime(const char* tz, const char*) { setenv("TZ", tz, 1); tzset(); }
static Alarm* alarmCore; static std::atomic<unsigned long> blockMs(0);
void setupServer(Alarm& alarm, String (*)()) { alarmCore = &alarm; }
void handleServerRequests() { simWait(blockMs.exchange(0)); }
void setup(); void loop();
// Le programme se relance à la place du précédent, connexions fermées ; un fichier lui passe ce que l'ESP32 aurait gardé
static void restart(const std::string& cause) {
  char kept[] = "/tmp/alarme-rtc-XXXXXX"; close(mkstemp(kept));
  std::ofstream(kept, std::ios::binary).write(__start_rtc_noinit, __stop_rtc_noinit - __start_rtc_noinit);
  setenv("ALARME_RTC", kept, 1); setenv("ALARME_CAUSE", cause.c_str(), 1); setenv("ALARME_ETAT", std::to_string(g_nvs["state"]).c_str(), 1);
  for (int fd = 3; fd < 1024; fd++) fcntl(fd, F_SETFD, FD_CLOEXEC);
  execl("/proc/self/exe", "esp32", (char*)nullptr); perror("redemarre"); _exit(1);
}
int main() {
  setvbuf(stdout, nullptr, _IOLBF, 0);
  // Temps réel : l'horloge du banc suit celle de l'ordinateur
  std::thread([] { for (;;) { g_millis = esp_timer_get_time() / 1000; simWait(1); } }).detach();
  if (!getenv("ALARME_NEUF")) { g_nvs["exit_s"] = 0; g_nvs["entry_s"] = 10; }
  g_nvs["state"] = DISARMED;
  if (const char* kept = getenv("ALARME_RTC")) {
    std::ifstream(kept, std::ios::binary).read(__start_rtc_noinit, __stop_rtc_noinit - __start_rtc_noinit); unlink(kept);
    g_nvs["state"] = atoi(getenv("ALARME_ETAT"));
  }
  setup(); loop();
  std::thread([] {
    std::string word; unsigned long n;
    while (std::cin >> word) {
      if (word == "pir" && std::cin >> n) g_pir = n;
      else if (word == "arme") alarmCore->arm(g_millis);
      else if (word == "fige" && std::cin >> n) blockMs = n;
      else if (word == "redemarre" && std::cin >> word) restart(word);
      else if (word == "etat") Serial.printf("ETAT %s %lu\n", alarmStateCode(alarmCore->state()), g_millis);
    }
    exit(0);
  }).detach();
  for (;;) loop();
}
