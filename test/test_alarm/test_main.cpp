// Tests du module Alarm sur hôte (T-0005) : pio test -e native
// L'horloge est un entier passé en argument, la NVS un stockage en mémoire (ADR-0001).

#include <unity.h>

#include <string>
#include <vector>

#include "Alarm.h"

static const uint32_t ALERT_DELAY_MS = ENTRY_DELAY_DEFAULT_S * 1000;

// Stockage simulé : la NVS de l'ESP32. Sans délai de sortie : seuls les tests des délais (T-0014) en règlent un
struct FakeStore : AlarmStore {
  bool saved = false;
  uint8_t value = 0;
  int writes = 0;
  bool delaysSaved = true;
  AlarmDelays delays = {ENTRY_DELAY_DEFAULT_S, 0};
  int delayWrites = 0;
  uint8_t load(uint8_t fallback) override { return saved ? value : fallback; }
  void save(uint8_t v) override {
    saved = true;
    value = v;
    writes++;
  }
  AlarmDelays loadDelays(AlarmDelays fallback) override { return delaysSaved ? delays : fallback; }
  void saveDelays(AlarmDelays d) override {
    delaysSaved = true;
    delays = d;
    delayWrites++;
  }
};

// Sortie d'alerte simulée : la LED, ou la sirène
struct FakeOutput : AlertOutput {
  bool active = false;
  uint32_t lastMs = 0;
  int calls = 0;
  void update(bool a, uint32_t nowMs) override {
    active = a;
    lastMs = nowMs;
    calls++;
  }
};

static FakeStore store;
static FakeOutput output;
static std::vector<std::string> events;
static void record(const char* event) { events.push_back(event); }

void setUp(void) {
  store = FakeStore();
  output = FakeOutput();
  events.clear();
}
void tearDown(void) {}

// Amène une alarme neuve (désarmée) dans l'état voulu, puis oublie les écritures et événements du trajet
static void reach(Alarm& a, AlarmState s, uint32_t t) {
  if (s != DISARMED) a.arm(t);
  if (s == MOTION_DETECTED || s == ALERT) a.update(true, t);
  if (s == ALERT) a.update(false, t + ALERT_DELAY_MS);
  TEST_ASSERT_EQUAL_INT(s, a.state());
  store.writes = 0;
  events.clear();
}

static void expectEvents(const std::vector<std::string>& expected) {
  TEST_ASSERT_EQUAL_INT_MESSAGE((int)expected.size(), (int)events.size(), "nombre d'evenements");
  for (size_t i = 0; i < expected.size(); i++) TEST_ASSERT_EQUAL_STRING(expected[i].c_str(), events[i].c_str());
}

static const AlarmState ALL_STATES[] = {DISARMED, ARMED_CALM, MOTION_DETECTED, ALERT};

// --- Restauration ---

static void test_premier_demarrage_desarme(void) {
  Alarm a(store, output, record);
  a.begin(0);
  TEST_ASSERT_EQUAL_INT(DISARMED, a.state());
  TEST_ASSERT_EQUAL_INT(0, store.writes);
  expectEvents({});
}

static void test_etat_sauvegarde_restaure_sans_reecriture(void) {
  for (AlarmState s : ALL_STATES) {
    setUp();
    store.saved = true;
    store.value = s;
    Alarm a(store, output, record);
    a.begin(1000);
    TEST_ASSERT_EQUAL_INT(s, a.state());
    TEST_ASSERT_EQUAL_INT(0, store.writes);
    expectEvents({});
  }
}

static void test_valeur_sauvegardee_inconnue_ignoree(void) {
  const uint8_t unknown[] = {ALERT + 1, 42, 255};
  for (uint8_t v : unknown) {
    setUp();
    store.saved = true;
    store.value = v;
    Alarm a(store, output, record);
    a.begin(0);
    TEST_ASSERT_EQUAL_INT(DISARMED, a.state());
    TEST_ASSERT_EQUAL_INT(0, store.writes);
  }
}

static void test_delai_entree_restaure_relance_en_entier(void) {
  store.saved = true;
  store.value = MOTION_DETECTED;
  Alarm a(store, output, record);
  a.begin(5000);
  TEST_ASSERT_EQUAL_INT(30, a.countdownSeconds(5000));
  a.update(false, 5000 + ALERT_DELAY_MS - 1);
  TEST_ASSERT_EQUAL_INT(MOTION_DETECTED, a.state());
  a.update(false, 5000 + ALERT_DELAY_MS);
  TEST_ASSERT_EQUAL_INT(ALERT, a.state());
}

// --- Armer ---

static void test_armer_depuis_desarme(void) {
  Alarm a(store, output, record);
  a.begin(0);
  a.arm(0);
  TEST_ASSERT_EQUAL_INT(ARMED_CALM, a.state());
  TEST_ASSERT_EQUAL_INT(ARMED_CALM, store.value);
  TEST_ASSERT_EQUAL_INT(1, store.writes);
  expectEvents({"ALARM_ON"});
}

static void test_armer_sans_effet_hors_desarme(void) {
  const AlarmState states[] = {ARMED_CALM, MOTION_DETECTED, ALERT};
  for (AlarmState s : states) {
    setUp();
    Alarm a(store, output, record);
    a.begin(0);
    reach(a, s, 1000);
    a.arm(1000);
    TEST_ASSERT_EQUAL_INT(s, a.state());
    TEST_ASSERT_EQUAL_INT(0, store.writes);
    expectEvents({});
  }
}

// --- Désarmer ---

static void test_desarmer_depuis_arme(void) {
  Alarm a(store, output, record);
  a.begin(0);
  reach(a, ARMED_CALM, 0);
  a.disarm();
  TEST_ASSERT_EQUAL_INT(DISARMED, a.state());
  TEST_ASSERT_EQUAL_INT(DISARMED, store.value);
  TEST_ASSERT_EQUAL_INT(1, store.writes);
  expectEvents({"ALARM_OFF"});
}

static void test_desarmer_pendant_delai_entree(void) {
  Alarm a(store, output, record);
  a.begin(0);
  reach(a, MOTION_DETECTED, 1000);
  a.disarm();
  TEST_ASSERT_EQUAL_INT(DISARMED, a.state());
  TEST_ASSERT_EQUAL_INT(DISARMED, store.value);
  expectEvents({"MOTION_STOP", "ALARM_OFF"});
  // Plus d'alerte une fois désarmé, même après le délai
  a.update(false, 1000 + ALERT_DELAY_MS);
  TEST_ASSERT_EQUAL_INT(DISARMED, a.state());
}

static void test_desarmer_en_alerte(void) {
  Alarm a(store, output, record);
  a.begin(0);
  reach(a, ALERT, 1000);
  a.disarm();
  TEST_ASSERT_EQUAL_INT(DISARMED, a.state());
  TEST_ASSERT_EQUAL_INT(DISARMED, store.value);
  expectEvents({"ALARM_OFF"});
}

static void test_desarmer_sans_effet_si_desarme(void) {
  Alarm a(store, output, record);
  a.begin(0);
  a.disarm();
  TEST_ASSERT_EQUAL_INT(DISARMED, a.state());
  TEST_ASSERT_EQUAL_INT(0, store.writes);
  expectEvents({});
}

// --- Mouvement et délai d'entrée ---

static void test_mouvement_ignore_si_desarme(void) {
  Alarm a(store, output, record);
  a.begin(0);
  a.update(true, 1000);
  TEST_ASSERT_EQUAL_INT(DISARMED, a.state());
  TEST_ASSERT_EQUAL_INT(0, store.writes);
  expectEvents({});
}

static void test_mouvement_arme_lance_le_delai(void) {
  Alarm a(store, output, record);
  a.begin(0);
  reach(a, ARMED_CALM, 0);
  a.update(false, 500);
  TEST_ASSERT_EQUAL_INT(ARMED_CALM, a.state());
  a.update(true, 1000);
  TEST_ASSERT_EQUAL_INT(MOTION_DETECTED, a.state());
  TEST_ASSERT_EQUAL_INT(MOTION_DETECTED, store.value);
  expectEvents({"MOTION_START"});
}

static void test_alerte_au_bout_du_delai(void) {
  Alarm a(store, output, record);
  a.begin(0);
  reach(a, ARMED_CALM, 0);
  a.update(true, 1000);
  a.update(true, 1000 + ALERT_DELAY_MS - 1);
  TEST_ASSERT_EQUAL_INT(MOTION_DETECTED, a.state());
  a.update(true, 1000 + ALERT_DELAY_MS);
  TEST_ASSERT_EQUAL_INT(ALERT, a.state());
  TEST_ASSERT_EQUAL_INT(ALERT, store.value);
  expectEvents({"MOTION_START", "ALERT_START"});
}

static void test_fin_du_mouvement_n_arrete_pas_le_delai(void) {
  Alarm a(store, output, record);
  a.begin(0);
  reach(a, ARMED_CALM, 0);
  a.update(true, 0);
  for (uint32_t t = 50; t < ALERT_DELAY_MS; t += 50) a.update(false, t);
  TEST_ASSERT_EQUAL_INT(MOTION_DETECTED, a.state());
  a.update(false, ALERT_DELAY_MS);
  TEST_ASSERT_EQUAL_INT(ALERT, a.state());
}

static void test_alerte_reste_en_alerte(void) {
  Alarm a(store, output, record);
  a.begin(0);
  reach(a, ALERT, 0);
  for (uint32_t t = ALERT_DELAY_MS; t < ALERT_DELAY_MS + 120000; t += 50) a.update(t % 100 == 0, t);
  TEST_ASSERT_EQUAL_INT(ALERT, a.state());
  TEST_ASSERT_EQUAL_INT(0, store.writes);
  expectEvents({});
}

static void test_compte_a_rebours(void) {
  Alarm a(store, output, record);
  a.begin(0);
  TEST_ASSERT_EQUAL_INT(0, a.countdownSeconds(0));
  reach(a, ARMED_CALM, 0);
  TEST_ASSERT_EQUAL_INT(0, a.countdownSeconds(0));
  a.update(true, 1000);
  TEST_ASSERT_EQUAL_INT(30, a.countdownSeconds(1000));
  TEST_ASSERT_EQUAL_INT(29, a.countdownSeconds(1001));
  TEST_ASSERT_EQUAL_INT(1, a.countdownSeconds(1000 + ALERT_DELAY_MS - 1000));
  TEST_ASSERT_EQUAL_INT(0, a.countdownSeconds(1000 + ALERT_DELAY_MS - 1));
  TEST_ASSERT_EQUAL_INT(0, a.countdownSeconds(1000 + ALERT_DELAY_MS));
  a.update(false, 1000 + ALERT_DELAY_MS);
  TEST_ASSERT_EQUAL_INT(0, a.countdownSeconds(1000 + ALERT_DELAY_MS));
}

// millis() repasse par zéro au bout de 49,7 jours : le délai doit tenir au passage
static void test_delai_au_passage_de_millis_par_zero(void) {
  const uint32_t start = 0xFFFFFFFFu - 1000;
  Alarm a(store, output, record);
  a.begin(0);
  reach(a, ARMED_CALM, 0);
  a.update(true, start);
  TEST_ASSERT_EQUAL_INT(30, a.countdownSeconds(start));
  a.update(false, start + 5000);  // après le passage par zéro
  TEST_ASSERT_EQUAL_INT(MOTION_DETECTED, a.state());
  TEST_ASSERT_EQUAL_INT(25, a.countdownSeconds(start + 5000));
  a.update(false, start + ALERT_DELAY_MS);
  TEST_ASSERT_EQUAL_INT(ALERT, a.state());
}

static void test_aucune_ecriture_sans_changement_d_etat(void) {
  Alarm a(store, output, record);
  a.begin(0);
  reach(a, ARMED_CALM, 0);
  for (uint32_t t = 0; t < 600000; t += 50) a.update(false, t);
  TEST_ASSERT_EQUAL_INT(ARMED_CALM, a.state());
  TEST_ASSERT_EQUAL_INT(0, store.writes);
}

// --- Sortie d'alerte ---

static void test_sortie_active_en_alerte_seulement(void) {
  for (AlarmState s : ALL_STATES) {
    setUp();
    Alarm a(store, output, record);
    a.begin(0);
    reach(a, s, 1000);
    // Un tour de plus sans rien qui change l'état, la sortie d'abord à l'opposé de ce qui est attendu
    output.active = (s != ALERT);
    a.update(false, 1000 + ALERT_DELAY_MS - 1);
    TEST_ASSERT_EQUAL_INT(s, a.state());
    TEST_ASSERT_EQUAL_INT_MESSAGE(s == ALERT, output.active, "sortie selon l'etat");
  }
}

static void test_sortie_active_des_le_passage_en_alerte(void) {
  Alarm a(store, output, record);
  a.begin(0);
  reach(a, MOTION_DETECTED, 1000);
  TEST_ASSERT_FALSE(output.active);
  a.update(false, 1000 + ALERT_DELAY_MS);
  TEST_ASSERT_EQUAL_INT(ALERT, a.state());
  TEST_ASSERT_TRUE(output.active);
}

// Après un redémarrage, l'alerte reprend sans attendre le premier tour de boucle (setup() dure plusieurs secondes)
static void test_sortie_restauree_au_demarrage(void) {
  for (AlarmState s : ALL_STATES) {
    setUp();
    store.saved = true;
    store.value = s;
    output.active = (s != ALERT);
    Alarm a(store, output, record);
    a.begin(1000);
    TEST_ASSERT_EQUAL_INT(1, output.calls);
    TEST_ASSERT_EQUAL_INT_MESSAGE(s == ALERT, output.active, "sortie selon l'etat restaure");
  }
}

static void test_sortie_coupee_juste_apres_desarmement(void) {
  Alarm a(store, output, record);
  a.begin(0);
  reach(a, ALERT, 0);
  TEST_ASSERT_TRUE(output.active);
  a.disarm();
  a.update(false, ALERT_DELAY_MS + 50);
  TEST_ASSERT_FALSE(output.active);
}

// Désarmer, réarmer et un mouvement dans le même tour : la sortie se coupe quand même
static void test_sortie_coupee_si_desarme_rearme_et_mouvement(void) {
  Alarm a(store, output, record);
  a.begin(0);
  reach(a, ALERT, 0);
  a.disarm();
  a.arm(ALERT_DELAY_MS + 50);
  a.update(true, ALERT_DELAY_MS + 50);
  TEST_ASSERT_EQUAL_INT(MOTION_DETECTED, a.state());
  TEST_ASSERT_FALSE(output.active);
}

// Le pilote tire son rythme de ces appels : un par tour, avec l'heure du tour
static void test_sortie_commandee_a_chaque_tour(void) {
  Alarm a(store, output, record);
  a.begin(0);
  reach(a, ALERT, 0);
  output.calls = 0;
  for (uint32_t t = ALERT_DELAY_MS; t < ALERT_DELAY_MS + 1000; t += 50) {
    a.update(false, t);
    TEST_ASSERT_EQUAL_UINT32(t, output.lastMs);
  }
  TEST_ASSERT_EQUAL_INT(20, output.calls);
}

// --- Délais d'entrée et de sortie (T-0014, ADR-0007) ---

static void expectDelays(uint32_t entryS, uint32_t exitS, AlarmDelays actual) {
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(entryS, actual.entryS, "delai d'entree");
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(exitS, actual.exitS, "delai de sortie");
}

static void test_delais_par_defaut(void) {
  store.delaysSaved = false;
  Alarm a(store, output, record);
  a.begin(0);
  expectDelays(30, 30, a.delays());
  TEST_ASSERT_EQUAL_INT(0, store.delayWrites);
}

static void test_armer_lance_le_delai_de_sortie(void) {
  store.delays = {30, 45};
  Alarm a(store, output, record);
  a.begin(0);
  a.arm(1000);
  TEST_ASSERT_EQUAL_INT(ARMING, a.state());
  TEST_ASSERT_EQUAL_INT(45, a.countdownSeconds(1000));
  TEST_ASSERT_EQUAL_INT(1, a.countdownSeconds(1000 + 44000));
  TEST_ASSERT_EQUAL_INT(0, a.countdownSeconds(1000 + 45000));
  expectEvents({"ALARM_ON"});
  a.update(false, 1000 + 44999);
  TEST_ASSERT_EQUAL_INT(ARMING, a.state());
  a.update(false, 1000 + 45000);
  TEST_ASSERT_EQUAL_INT(ARMED_CALM, a.state());
  TEST_ASSERT_EQUAL_INT(0, a.countdownSeconds(1000 + 45000));
  expectEvents({"ALARM_ON"});
}

static void test_mouvement_ignore_pendant_le_delai_de_sortie(void) {
  store.delays = {30, 30};
  Alarm a(store, output, record);
  a.begin(0);
  a.arm(0);
  events.clear();
  for (uint32_t t = 0; t < 30000; t += 50) {
    a.update(true, t);
    TEST_ASSERT_EQUAL_INT(ARMING, a.state());
    TEST_ASSERT_FALSE(output.active);
  }
  a.update(false, 30000);
  // Rien n'en reste : pas d'alerte 30 s après le mouvement
  for (uint32_t t = 30050; t < 120000; t += 50) a.update(false, t);
  TEST_ASSERT_EQUAL_INT(ARMED_CALM, a.state());
  expectEvents({});
}

static void test_mouvement_apres_le_delai_de_sortie_lance_celui_d_entree(void) {
  store.delays = {20, 30};
  Alarm a(store, output, record);
  a.begin(0);
  a.arm(0);
  a.update(false, 30000);
  a.update(true, 40000);
  TEST_ASSERT_EQUAL_INT(MOTION_DETECTED, a.state());
  TEST_ASSERT_EQUAL_INT(20, a.countdownSeconds(40000));
  a.update(false, 59999);
  TEST_ASSERT_EQUAL_INT(MOTION_DETECTED, a.state());
  a.update(false, 60000);
  TEST_ASSERT_EQUAL_INT(ALERT, a.state());
  expectEvents({"ALARM_ON", "MOTION_START", "ALERT_START"});
}

// Quelqu'un est encore là quand le délai de sortie finit : c'est un mouvement comme un autre
static void test_mouvement_qui_dure_a_la_fin_du_delai_de_sortie(void) {
  store.delays = {30, 30};
  Alarm a(store, output, record);
  a.begin(0);
  a.arm(0);
  for (uint32_t t = 0; t <= 30050; t += 50) a.update(true, t);
  TEST_ASSERT_EQUAL_INT(MOTION_DETECTED, a.state());
  TEST_ASSERT_EQUAL_INT(30, a.countdownSeconds(30050));
}

static void test_desarmer_pendant_le_delai_de_sortie(void) {
  store.delays = {30, 30};
  Alarm a(store, output, record);
  a.begin(0);
  a.arm(0);
  a.update(true, 10000);
  a.disarm();
  TEST_ASSERT_EQUAL_INT(DISARMED, a.state());
  TEST_ASSERT_EQUAL_INT(DISARMED, store.value);
  TEST_ASSERT_EQUAL_INT(0, a.countdownSeconds(10000));
  a.update(true, 40000);
  TEST_ASSERT_EQUAL_INT(DISARMED, a.state());
  expectEvents({"ALARM_ON", "ALARM_OFF"});
}

static void test_armer_de_nouveau_ne_prolonge_pas_le_delai_de_sortie(void) {
  store.delays = {30, 30};
  Alarm a(store, output, record);
  a.begin(0);
  a.arm(0);
  a.arm(20000);
  TEST_ASSERT_EQUAL_INT(10, a.countdownSeconds(20000));
  a.update(false, 30000);
  TEST_ASSERT_EQUAL_INT(ARMED_CALM, a.state());
  expectEvents({"ALARM_ON"});
}

// La NVS ne connaît pas le délai de sortie : un redémarrage laisse l'alarme armée, sans le relancer
static void test_redemarrage_pendant_le_delai_de_sortie(void) {
  store.delays = {30, 30};
  Alarm before(store, output, record);
  before.begin(0);
  before.arm(0);
  before.update(false, 10000);
  TEST_ASSERT_EQUAL_INT(ARMED_CALM, store.value);
  Alarm after(store, output, record);
  after.begin(0);
  TEST_ASSERT_EQUAL_INT(ARMED_CALM, after.state());
  // Et finir le délai n'écrit rien de plus
  before.update(false, 30000);
  TEST_ASSERT_EQUAL_INT(ARMED_CALM, before.state());
  TEST_ASSERT_EQUAL_INT(1, store.writes);
}

static void test_delai_de_sortie_au_passage_de_millis_par_zero(void) {
  const uint32_t start = 0xFFFFFFFFu - 1000;
  store.delays = {30, 30};
  Alarm a(store, output, record);
  a.begin(0);
  a.arm(start);
  a.update(true, start + 5000);  // après le passage par zéro
  TEST_ASSERT_EQUAL_INT(ARMING, a.state());
  TEST_ASSERT_EQUAL_INT(25, a.countdownSeconds(start + 5000));
  a.update(false, start + 30000);
  TEST_ASSERT_EQUAL_INT(ARMED_CALM, a.state());
}

static void test_delais_regles_gardes_apres_un_redemarrage(void) {
  Alarm before(store, output, record);
  before.begin(0);
  TEST_ASSERT_TRUE(before.setDelays(45, 60));
  expectDelays(45, 60, before.delays());
  Alarm after(store, output, record);
  after.begin(0);
  expectDelays(45, 60, after.delays());
  after.arm(0);
  after.update(false, 59999);
  TEST_ASSERT_EQUAL_INT(ARMING, after.state());
  after.update(false, 60000);
  after.update(true, 60050);
  after.update(false, 60050 + 44999);
  TEST_ASSERT_EQUAL_INT(MOTION_DETECTED, after.state());
  after.update(false, 60050 + 45000);
  TEST_ASSERT_EQUAL_INT(ALERT, after.state());
}

static void test_delais_aux_bornes_acceptes(void) {
  Alarm a(store, output, record);
  a.begin(0);
  TEST_ASSERT_TRUE(a.setDelays(10, 0));
  expectDelays(10, 0, a.delays());
  TEST_ASSERT_TRUE(a.setDelays(120, 120));
  expectDelays(120, 120, store.delays);
}

static void test_delais_hors_bornes_refuses(void) {
  Alarm a(store, output, record);
  a.begin(0);
  a.setDelays(45, 60);
  store.delayWrites = 0;
  const AlarmDelays refused[] = {{9, 60},   {121, 60},           {0, 60},   {45, 121},
                                 {300, 60}, {(uint32_t)-1, 60}, {45, 256}, {45, (uint32_t)-1}};
  for (AlarmDelays d : refused) {
    TEST_ASSERT_FALSE(a.setDelays(d.entryS, d.exitS));
    expectDelays(45, 60, a.delays());
  }
  TEST_ASSERT_EQUAL_INT(0, store.delayWrites);
}

// Une NVS abîmée, ou des bornes changées par un nouveau firmware : chaque délai se juge seul
static void test_delais_sauvegardes_hors_bornes_ignores(void) {
  store.delays = {3, 60};
  Alarm a(store, output, record);
  a.begin(0);
  expectDelays(30, 60, a.delays());
  store.delays = {45, 9999};
  Alarm b(store, output, record);
  b.begin(0);
  expectDelays(45, 30, b.delays());
  TEST_ASSERT_EQUAL_INT(0, store.delayWrites);
}

static void test_regler_les_memes_delais_n_ecrit_rien(void) {
  Alarm a(store, output, record);
  a.begin(0);
  TEST_ASSERT_TRUE(a.setDelays(45, 60));
  TEST_ASSERT_TRUE(a.setDelays(45, 60));
  TEST_ASSERT_EQUAL_INT(1, store.delayWrites);
}

// Un délai en cours finit comme il a commencé : ni alerte avancée d'un coup, ni alerte repoussée
static void test_regler_pendant_un_delai_vaut_pour_le_suivant(void) {
  store.delays = {60, 60};
  Alarm a(store, output, record);
  a.begin(0);
  a.arm(0);
  a.setDelays(60, 10);
  a.update(false, 59999);
  TEST_ASSERT_EQUAL_INT(ARMING, a.state());
  a.update(false, 60000);
  TEST_ASSERT_EQUAL_INT(ARMED_CALM, a.state());
  a.update(true, 70000);
  a.setDelays(10, 10);
  TEST_ASSERT_EQUAL_INT(40, a.countdownSeconds(90000));
  a.update(false, 70000 + 59999);
  TEST_ASSERT_EQUAL_INT(MOTION_DETECTED, a.state());
  a.update(false, 70000 + 60000);
  TEST_ASSERT_EQUAL_INT(ALERT, a.state());
  a.disarm();
  a.arm(200000);
  a.update(false, 210000);
  TEST_ASSERT_EQUAL_INT(ARMED_CALM, a.state());
  a.update(true, 210050);
  a.update(false, 220050);
  TEST_ASSERT_EQUAL_INT(ALERT, a.state());
}

static void test_sans_rappel_d_evenement(void) {
  Alarm a(store, output, nullptr);
  a.begin(0);
  a.arm(0);
  a.update(true, 0);
  a.disarm();
  TEST_ASSERT_EQUAL_INT(DISARMED, a.state());
  TEST_ASSERT_EQUAL_INT(3, store.writes);
}

// Lus par la page web et par le serveur : les changer casse les deux
static void test_nom_de_chaque_etat(void) {
  TEST_ASSERT_EQUAL_STRING("DISARMED", alarmStateCode(DISARMED));
  TEST_ASSERT_EQUAL_STRING("ARMING", alarmStateCode(ARMING));
  TEST_ASSERT_EQUAL_STRING("CALM", alarmStateCode(ARMED_CALM));
  TEST_ASSERT_EQUAL_STRING("MOTION", alarmStateCode(MOTION_DETECTED));
  TEST_ASSERT_EQUAL_STRING("ALERT", alarmStateCode(ALERT));
}

#ifdef ALARM_CONTRE_EPREUVE
// Faux exprès, compilé seulement pour la contre-épreuve du workflow Firmware, qui vérifie que ce test
// échoue et rend `pio test` en échec : un test qui casse rend la CI rouge.
static void test_contre_epreuve(void) {
  Alarm a(store, output, record);
  a.begin(0);
  TEST_ASSERT_EQUAL_INT(ARMED_CALM, a.state());
}
#endif

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(test_premier_demarrage_desarme);
  RUN_TEST(test_nom_de_chaque_etat);
  RUN_TEST(test_etat_sauvegarde_restaure_sans_reecriture);
  RUN_TEST(test_valeur_sauvegardee_inconnue_ignoree);
  RUN_TEST(test_delai_entree_restaure_relance_en_entier);
  RUN_TEST(test_armer_depuis_desarme);
  RUN_TEST(test_armer_sans_effet_hors_desarme);
  RUN_TEST(test_desarmer_depuis_arme);
  RUN_TEST(test_desarmer_pendant_delai_entree);
  RUN_TEST(test_desarmer_en_alerte);
  RUN_TEST(test_desarmer_sans_effet_si_desarme);
  RUN_TEST(test_mouvement_ignore_si_desarme);
  RUN_TEST(test_mouvement_arme_lance_le_delai);
  RUN_TEST(test_alerte_au_bout_du_delai);
  RUN_TEST(test_fin_du_mouvement_n_arrete_pas_le_delai);
  RUN_TEST(test_alerte_reste_en_alerte);
  RUN_TEST(test_compte_a_rebours);
  RUN_TEST(test_delai_au_passage_de_millis_par_zero);
  RUN_TEST(test_aucune_ecriture_sans_changement_d_etat);
  RUN_TEST(test_sortie_active_en_alerte_seulement);
  RUN_TEST(test_sortie_active_des_le_passage_en_alerte);
  RUN_TEST(test_sortie_restauree_au_demarrage);
  RUN_TEST(test_sortie_coupee_juste_apres_desarmement);
  RUN_TEST(test_sortie_coupee_si_desarme_rearme_et_mouvement);
  RUN_TEST(test_sortie_commandee_a_chaque_tour);
  RUN_TEST(test_delais_par_defaut);
  RUN_TEST(test_armer_lance_le_delai_de_sortie);
  RUN_TEST(test_mouvement_ignore_pendant_le_delai_de_sortie);
  RUN_TEST(test_mouvement_apres_le_delai_de_sortie_lance_celui_d_entree);
  RUN_TEST(test_mouvement_qui_dure_a_la_fin_du_delai_de_sortie);
  RUN_TEST(test_desarmer_pendant_le_delai_de_sortie);
  RUN_TEST(test_armer_de_nouveau_ne_prolonge_pas_le_delai_de_sortie);
  RUN_TEST(test_redemarrage_pendant_le_delai_de_sortie);
  RUN_TEST(test_delai_de_sortie_au_passage_de_millis_par_zero);
  RUN_TEST(test_delais_regles_gardes_apres_un_redemarrage);
  RUN_TEST(test_delais_aux_bornes_acceptes);
  RUN_TEST(test_delais_hors_bornes_refuses);
  RUN_TEST(test_delais_sauvegardes_hors_bornes_ignores);
  RUN_TEST(test_regler_les_memes_delais_n_ecrit_rien);
  RUN_TEST(test_regler_pendant_un_delai_vaut_pour_le_suivant);
  RUN_TEST(test_sans_rappel_d_evenement);
#ifdef ALARM_CONTRE_EPREUVE
  RUN_TEST(test_contre_epreuve);
#endif
  return UNITY_END();
}
