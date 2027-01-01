#include <Arduino.h>
#include "WiFiManager.h"
#include "TimeManager.h"
#include "HttpServer.h"
#include "Alarm.h"
#include "EventQueue.h"
#include "LedAlertOutput.h"
#include "MqttLink.h"
#include "DetectionHistory.h"
#include "SDManager.h"
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <atomic>
#include <esp_attr.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <string.h>

const int PIR_PIN = 34;
const int LED_PIN = 4;  // tient lieu de sirène pour l'instant

bool timeSynced   = false;  // heure fiable, annoncée sur la console
bool ntpStarted   = false;
bool serverStarted = false;
unsigned long lastSDCheck = 0;
const unsigned long SD_CHECK_INTERVAL = 30000;  // Vérifier la SD toutes les 30s
// Temps de stabilisation du PIR après sa mise sous tension (à ajuster selon le modèle)
const unsigned long PIR_WARMUP_MS = 60000;
// Watchdog : une tâche bloquée plus longtemps, la détection ou loop(), redémarre l'ESP32, qui reprend son état.
// Au-dessus du plus long tour de loop() légitime, sous le délai d'entrée (calcul : ADR-0003)
const uint32_t WDT_TIMEOUT_S = 20;

// La détection a sa propre tâche, que ni le serveur web, ni la carte SD, ni le WiFi ne bloquent (ADR-0005) : même
// cœur que loop(), dont la priorité est 1, et qu'elle interrompt
const uint32_t DETECTION_PERIOD_MS = 50;
const UBaseType_t DETECTION_PRIORITY = 5;
const uint32_t DETECTION_STACK_BYTES = 6144;

// NVS : l'état de l'alarme et ses délais survivent aux redémarrages (coupure, crash)
class NvsStore : public AlarmStore {
 public:
  void begin() { prefs_.begin("alarme", false); }
  uint8_t load(uint8_t fallback) override { return prefs_.getUChar("state", fallback); }
  void save(uint8_t value) override { prefs_.putUChar("state", value); }
  AlarmDelays loadDelays(AlarmDelays fallback) override {
    return {prefs_.getUInt("entry_s", fallback.entryS), prefs_.getUInt("exit_s", fallback.exitS)};
  }
  void saveDelays(AlarmDelays delays) override {
    prefs_.putUInt("entry_s", delays.entryS);
    prefs_.putUInt("exit_s", delays.exitS);
  }
 private:
  Preferences prefs_;
};

static void onAlarmEvent(const char* event);

static NvsStore nvsStore;
static LedAlertOutput alertOutput(LED_PIN);  // la sirène la remplacera ici (ADR-0002)
static Alarm alarmCore(nvsStore, alertOutput, onAlarmEvent);  // la machine à états (lib/Alarm)
static bool pirWarmingUp = false;  // PIR ignoré tant qu'il se stabilise

static TaskHandle_t loopTask;   // celle de setup() et de loop()
static TaskHandle_t detection;
static TaskHandle_t serverLink;  // nullptr tant que la liaison avec le serveur n'est pas réglée

// File du journal : la détection y dépose ses événements sans attendre, loop() les écrit. En mémoire RTC, que rien
// n'initialise : si loop() reste figée jusqu'au redémarrage, l'alerte s'écrit après lui. Pendant un blocage de loop(),
// seuls s'ajoutent le mouvement, l'alerte, et ce que le serveur arme ou désarme, plus les traces du PIR dans le firmware
// d'essais
RTC_NOINIT_ATTR static EventQueueMemory journalMemory;
static EventQueue journalQueue(journalMemory);
static std::atomic<uint32_t> journalLost(0);
static const char PIR_READY[] = "PIR_READY";  // pour la console seulement
#ifdef ALARME_DEBUG_HEAP
static const char PIR_HIGH[] = "PIR_HIGH", PIR_LOW[] = "PIR_LOW";  // de même
#endif

// Les événements arrivés avant l'heure, hors du journal jusqu'à leur date (ADR-0006). Touchés par loop() seule
RTC_NOINIT_ATTR static EventQueueMemory undatedMemory;
static EventQueue undatedEvents(undatedMemory);

// Les événements que le serveur n'a pas encore reçus (ADR-0008) : la tâche `liaison` les envoie sans passer par loop(),
// qu'un blocage du serveur web arrête. Sans serveur joignable, les plus anciens sont oubliés
RTC_NOINIT_ATTR static EventQueueMemory unsentMemory;
static EventQueue unsentEvents(unsentMemory);

// Chaque événement garde son instant : une date, ou les secondes depuis la mise sous tension
static uint32_t eventTime() { return isTimeSynced() ? time(nullptr) : msSincePowerOn() / 1000; }

static void postEvent(const char* event, uint32_t at) {
  if (!journalQueue.push(event, at)) journalLost++;
}

// Le PIR et la mémoire RTC n'ont été privés de courant que si l'ESP32 l'a été (même alimentation)
static bool powerWasCut(esp_reset_reason_t reason) {
  return reason == ESP_RST_POWERON || reason == ESP_RST_BROWNOUT || reason == ESP_RST_UNKNOWN;
}

// L'événement qui dit un redémarrage, sa cause dans son nom (ADR-0009). 15 caractères au plus, la taille d'une place de file
static const char* bootEvent(esp_reset_reason_t reason) {
  switch (reason) {
    case ESP_RST_POWERON:  return "BOOT_POWER";  // ou le bouton EN de la carte : l'ESP32 ne les distingue pas
    case ESP_RST_BROWNOUT: return "BOOT_BROWNOUT";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:      return "BOOT_WATCHDOG";
    case ESP_RST_PANIC:    return "BOOT_CRASH";
    case ESP_RST_SW:       return "BOOT_SOFTWARE";
    default:               return "BOOT_OTHER";
  }
}

// Mouvement vu par le PIR, ignoré pendant sa stabilisation : entière après une mise sous tension, ce qu'il en restait
// après un autre redémarrage
static bool readMotion() {
  if (pirWarmingUp) {
    if (msSincePowerOn() < PIR_WARMUP_MS) return false;
    pirWarmingUp = false;
    postEvent(PIR_READY, eventTime());
  }
  return digitalRead(PIR_PIN);
}

#ifdef ALARME_DEBUG_HEAP
// Chaque changement du PIR, même ignoré, pour mesurer sa stabilisation et le temps qu'il reste actif après un mouvement
// (docs/ESSAIS.md). Toujours en millisecondes depuis la mise sous tension, heure connue ou non
static void tracePir() {
  static int last = -1;
  int level = digitalRead(PIR_PIN);
  if (level == last) return;
  last = level;
  if (!journalQueue.push(level ? PIR_HIGH : PIR_LOW, msSincePowerOn())) journalLost++;
}
#endif

static const char* stateName(AlarmState s) {
  switch (s) {
    case ARMED_CALM:      return "arme";
    case MOTION_DETECTED: return "mouvement (delai d'entree relance)";
    case ALERT:           return "ALERTE";
    default:              return "desarme";
  }
}

// Au journal et au serveur : chaque événement de la machine à états, et chaque redémarrage. Pour les premiers, appelé verrou
// du module pris, par la détection, loop() ou la liaison
static void onAlarmEvent(const char* event) {
  uint32_t at = eventTime();
  postEvent(event, at);
  if (mqttLinkConfigured()) unsentEvents.pushLatest(event, at);
}

// Journal en RAM et sur la carte, si elle est là (reconnectée par checkSD())
static void recordEvent(const char* event, time_t at) {
  motionHistory.addEvent(event, at);
  SDManager::writeDetectionEvent(event, at);
}

// L'heure connue, date et journalise ce qui l'attendait. Une seule date de mise sous tension pour tous : leur ordre reste
static void dateUndatedEvents() {
  time_t powerOn = powerOnDate();
  PendingEvent item;
  while (powerOn && undatedEvents.take(item)) {
    esp_task_wdt_reset();  // jusqu'à 48 écritures sur la carte : tant que ça avance, la boucle n'est pas figée
    recordEvent(item.event, powerOn + item.at);
  }
}

// Plein : le plus ancien laisse sa place, comme dans l'historique en RAM
static void keepUndated(const PendingEvent& item) {
  if (undatedEvents.push(item.event, item.at)) return;
  PendingEvent oldest;
  undatedEvents.take(oldest);
  undatedEvents.push(item.event, item.at);
  Serial.printf("[Journal] Trop d'evenements sans heure : le plus ancien est oublie (%s)\n", oldest.event);
}

// Pour la page, en JSON séparé par des virgules : sans date ("t" nul), avec les secondes écoulées depuis ("age")
static String undatedEventsJSON() {
  String json;
  PendingEvent item;
  uint32_t now = msSincePowerOn() / 1000;
  for (uint32_t i = 0; undatedEvents.peek(i, item); i++) {
    if (i) json += ",";
    long age = now > item.at ? now - item.at : 0;
    json += "{\"ts\":\"\",\"e\":\"" + String(item.event) + "\",\"t\":null,\"age\":" + String(age) + "}";
  }
  return json;
}

// Écrit ce que la file a reçu : journal, puis trace série. Dans loop(), où la carte peut bloquer
static void writeJournal() {
  PendingEvent item;
  while (journalQueue.take(item)) {
    if (!strcmp(item.event, PIR_READY)) {
      Serial.println("PIR pret");
      continue;
    }
#ifdef ALARME_DEBUG_HEAP
    if (!strcmp(item.event, PIR_HIGH) || !strcmp(item.event, PIR_LOW)) {
      Serial.printf("[PIR] %s a %u ms\n", strcmp(item.event, PIR_LOW) ? "actif" : "repos", (unsigned)item.at);
      continue;
    }
#endif
    if (isDated(item.at)) {
      dateUndatedEvents();  // d'abord ceux d'avant lui
      recordEvent(item.event, item.at);
    } else {
      keepUndated(item);
    }
    AlarmDelays delays = alarmCore.delays();
    if      (!strcmp(item.event, "ALARM_ON"))     Serial.printf("Systeme arme - %u s pour sortir\n", (unsigned)delays.exitS);
    else if (!strcmp(item.event, "ALARM_OFF"))    Serial.println("Systeme desarme");
    else if (!strcmp(item.event, "MOTION_START")) Serial.printf("Mouvement detecte - %u s avant alerte\n", (unsigned)delays.entryS);
    else if (!strcmp(item.event, "ALERT_START"))  Serial.println("!!! ALERTE DECLENCHEE !!!");
  }
  dateUndatedEvents();
  if (uint32_t lost = journalLost.exchange(0)) Serial.printf("[Journal] File pleine : %u evenement(s) perdu(s)\n", (unsigned)lost);
}

// Le délai vaut aussi pour la tâche d'inactivité du cœur 0, que le cœur Arduino surveille déjà (5 s par défaut) :
// le watchdog de tâche n'en a qu'un
static void startWatchdog() {
  esp_err_t err = esp_task_wdt_init(WDT_TIMEOUT_S, true);  // true : panique, donc redémarrage
  if (err != ESP_OK) Serial.printf("[Watchdog] ECHEC (code %d) : une tache figee ne redemarrera pas l'ESP32\n", (int)err);
}

static void watchTask(TaskHandle_t task, const char* name) {
  esp_err_t err = esp_task_wdt_add(task);
  if (err != ESP_OK) Serial.printf("[Watchdog] ECHEC (code %d) : tache %s non surveillee\n", (int)err, name);
}

// Lit le PIR, fait avancer l'alarme et commande la sortie d'alerte, à rythme fixe. N'attend jamais rien de lent :
// ni réseau, ni carte SD, ni console
static void detectionTask(void*) {
  bool loopWatched = true;  // par setup()
  TickType_t lastWake = xTaskGetTickCount();
  for (;;) {
    esp_task_wdt_reset();
    savePowerClock();
#ifdef ALARME_DEBUG_HEAP
    tracePir();
#endif
    alarmCore.update(readMotion(), millis());

    // Un redémarrage relance le délai d'entrée et coupe court à celui de sortie (ADR-0007) : loop() figée ne le
    // provoque pas pendant ces délais, l'alerte passe d'abord. Hors de là, il rend la page web, donc le désarmement
    AlarmState state = alarmCore.state();
    bool watchLoop = state != MOTION_DETECTED && state != ARMING;
    if (watchLoop != loopWatched) {
      esp_err_t err = watchLoop ? esp_task_wdt_add(loopTask) : esp_task_wdt_delete(loopTask);
      if (err == ESP_OK) loopWatched = watchLoop;  // sinon, au tour suivant
    }
    vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(DETECTION_PERIOD_MS));
  }
}

// Pile et descripteur réservés à la compilation : la création ne peut pas manquer de mémoire
static void startDetection() {
  static StackType_t stack[DETECTION_STACK_BYTES];
  static StaticTask_t taskBuffer;
  detection = xTaskCreateStaticPinnedToCore(detectionTask, "detection", DETECTION_STACK_BYTES, NULL,
                                            DETECTION_PRIORITY, stack, &taskBuffer, ARDUINO_RUNNING_CORE);
  watchTask(detection, "detection");
}

void setup() {
  Serial.begin(9600);
  loopTask = xTaskGetCurrentTaskHandle();
  startWatchdog();  // d'abord : tout setup() est surveillé, et tient bien en deçà du délai (ADR-0004)
  watchTask(loopTask, "loop");
  pinMode(PIR_PIN, INPUT);
  alertOutput.begin();

  // Restaurer l'état d'avant le redémarrage (désarmé au tout premier démarrage)
  nvsStore.begin();
  alarmCore.begin(millis());

  setupTimezone();  // des événements d'avant le redémarrage peuvent s'écrire avant le retour du WiFi
  esp_reset_reason_t reason = esp_reset_reason();
  // Temps illisible sans coupure de courant : PIR supposé stabilisé, et ce qui attendait une date ne peut plus en avoir
  bool clockKept = beginPowerClock(powerWasCut(reason), PIR_WARMUP_MS);
  journalQueue.begin(!powerWasCut(reason));
  undatedEvents.begin(clockKept);
  unsentEvents.begin(clockKept, esp_random());
  onAlarmEvent(bootEvent(reason));  // après ce qui attendait d'avant, avant tout ce que la détection verra
  pirWarmingUp = msSincePowerOn() < PIR_WARMUP_MS;
  bool pirStabilizing = pirWarmingUp;
  AlarmState restored = alarmCore.state();

  startDetection();  // avant la carte SD et le WiFi : le PIR est lu pendant qu'ils démarrent

  SDManager::setupSD();  // un seul essai ; checkSD() retente depuis loop()

  setupWiFi();
  serverLink = startMqttLink(alarmCore, unsentEvents);
  Serial.printf("Systeme demarre (etat restaure : %s)%s%s\n", stateName(restored),
                pirStabilizing ? " - PIR en stabilisation" : "",
                (reason == ESP_RST_TASK_WDT || reason == ESP_RST_WDT) ? " - redemarre par le watchdog" : "");
}

void loop() {
  esp_task_wdt_reset();

  handleWiFi();

  if (isWiFiConnected()) {
    if (!ntpStarted) {
      setupTime();
      ntpStarted = true;
    }
    if (!serverStarted) {
      setupServer(alarmCore, undatedEventsJSON);
      serverStarted = true;
    }
    handleServerRequests();
  }

  // L'heure devient fiable dès que SNTP a répondu (vérifié à chaque tour)
  if (!timeSynced && isTimeSynced()) {
    timeSynced = true;
    Serial.print("[Time] Synchronise: ");
    Serial.println(getFormattedTime());
  }

  // Vérifier la SD périodiquement
  if (millis() - lastSDCheck >= SD_CHECK_INTERVAL) {
    lastSDCheck = millis();
    SDManager::checkSD();
  }

  writeJournal();

#ifdef ALARME_DEBUG_HEAP
  // Marge de pile des tâches, jamais mesurée sur l'ESP32 réel (ADR-0005, ADR-0008)
  static unsigned long lastStackLog = 0;
  if (millis() - lastStackLog > 5000) {
    lastStackLog = millis();
    Serial.printf("[Pile] detection : %u octets jamais utilises\n", (unsigned)uxTaskGetStackHighWaterMark(detection));
    if (serverLink) Serial.printf("[Pile] liaison : %u octets jamais utilises\n", (unsigned)uxTaskGetStackHighWaterMark(serverLink));
  }
#endif

  delay(50);
}
