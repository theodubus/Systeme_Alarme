// Tests de la file du journal sur hôte : pio test -e native
// La mémoire RTC est une variable du test ; un redémarrage, une file neuve sur la même mémoire (ADR-0005)

#include <string.h>
#include <unity.h>

#include <string>

#include "EventQueue.h"

static EventQueueMemory memory;

void setUp(void) { memset(&memory, 0xA5, sizeof(memory)); }  // mise sous tension : contenu quelconque
void tearDown(void) {}

static void expectNext(EventQueue& q, const char* event, uint32_t at) {
  PendingEvent e;
  TEST_ASSERT_TRUE_MESSAGE(q.take(e), event);
  TEST_ASSERT_EQUAL_STRING(event, e.event);
  TEST_ASSERT_EQUAL_UINT32(at, e.at);
}
static void expectEmpty(EventQueue& q) {
  PendingEvent e;
  TEST_ASSERT_FALSE(q.take(e));
}

void test_rend_dans_l_ordre_une_fois_chacun(void) {
  EventQueue q(memory);
  q.begin(false);
  expectEmpty(q);
  q.push("MOTION_START", 100);
  q.push("ALERT_START", 130);
  expectNext(q, "MOTION_START", 100);
  q.push("ALARM_OFF", 140);
  expectNext(q, "ALERT_START", 130);
  expectNext(q, "ALARM_OFF", 140);
  expectEmpty(q);
}

void test_pleine_refuse_le_nouveau_et_garde_les_anciens(void) {
  EventQueue q(memory);
  q.begin(false);
  // Décalée d'abord : la file pleine fait le tour de sa mémoire
  PendingEvent e;
  for (int i = 0; i < 5; i++) { q.push("PIR_READY", 1); q.take(e); }
  for (uint32_t i = 0; i < EventQueueMemory::CAPACITY; i++) TEST_ASSERT_TRUE(q.push("ALARM_ON", i));
  TEST_ASSERT_FALSE(q.push("ALARM_OFF", 99));
  for (uint32_t i = 0; i < EventQueueMemory::CAPACITY; i++) expectNext(q, "ALARM_ON", i);
  expectEmpty(q);
}

void test_se_lit_sans_retirer_du_plus_ancien_au_plus_recent(void) {
  EventQueue q(memory);
  q.begin(false);
  PendingEvent e;
  TEST_ASSERT_FALSE(q.peek(0, e));
  // Décalée d'abord : la lecture fait le tour de la mémoire
  for (uint32_t i = 0; i < EventQueueMemory::CAPACITY - 1; i++) { q.push("PIR_READY", 1); q.take(e); }
  q.push("MOTION_START", 100);
  q.push("ALERT_START", 130);
  TEST_ASSERT_TRUE(q.peek(0, e));
  TEST_ASSERT_EQUAL_STRING("MOTION_START", e.event);
  TEST_ASSERT_TRUE(q.peek(1, e));
  TEST_ASSERT_EQUAL_STRING("ALERT_START", e.event);
  TEST_ASSERT_EQUAL_UINT32(130, e.at);
  TEST_ASSERT_FALSE(q.peek(2, e));
  expectNext(q, "MOTION_START", 100);
  expectNext(q, "ALERT_START", 130);
  expectEmpty(q);
}

void test_un_redemarrage_sans_coupure_garde_ce_qui_attend(void) {
  EventQueue before(memory);
  before.begin(false);
  before.push("ALARM_ON", 90);
  expectNext(before, "ALARM_ON", 90);
  before.push("MOTION_START", 100);
  before.push("ALERT_START", 130);
  EventQueue after(memory);
  after.begin(true);
  expectNext(after, "MOTION_START", 100);  // ce qui était déjà pris ne revient pas
  expectNext(after, "ALERT_START", 130);
  expectEmpty(after);
}

void test_une_mise_sous_tension_vide_la_file(void) {
  EventQueue before(memory);
  before.begin(false);
  before.push("ALERT_START", 130);
  EventQueue after(memory);
  after.begin(false);
  expectEmpty(after);
}

void test_une_memoire_illisible_vide_la_file(void) {
  EventQueue q(memory);
  q.begin(true);
  expectEmpty(q);
  q.push("ALERT_START", 130);
  memory.items[0].at ^= 1;  // un seul bit
  EventQueue after(memory);
  after.begin(true);
  expectEmpty(after);
  memset(&memory, 0, sizeof(memory));
  EventQueue zero(memory);
  zero.begin(true);
  TEST_ASSERT_TRUE(zero.push("ALARM_ON", 1));
  expectNext(zero, "ALARM_ON", 1);
}

void test_un_nom_trop_long_est_coupe(void) {
  EventQueue q(memory);
  q.begin(false);
  q.push("UN_NOM_D_EVENEMENT_TROP_LONG", 1);
  expectNext(q, std::string("UN_NOM_D_EVENEMENT_TROP_LONG").substr(0, 15).c_str(), 1);
}

// --- Retirer seulement une fois reçu (ADR-0008) ---

void test_le_plus_ancien_ne_sort_qu_avec_son_rang(void) {
  EventQueue q(memory);
  q.begin(false, 7);
  PendingEvent e;
  uint32_t rank = 99;
  TEST_ASSERT_FALSE(q.oldest(e, rank));
  TEST_ASSERT_FALSE(q.removeOldest(0));
  q.push("MOTION_START", 100);
  q.push("ALERT_START", 130);
  TEST_ASSERT_TRUE(q.oldest(e, rank));
  TEST_ASSERT_EQUAL_STRING("MOTION_START", e.event);
  TEST_ASSERT_EQUAL_UINT32(0, rank);
  TEST_ASSERT_FALSE(q.removeOldest(1));
  TEST_ASSERT_TRUE(q.removeOldest(0));
  TEST_ASSERT_FALSE(q.removeOldest(0));  // déjà sorti
  TEST_ASSERT_TRUE(q.oldest(e, rank));
  TEST_ASSERT_EQUAL_STRING("ALERT_START", e.event);
  TEST_ASSERT_EQUAL_UINT32(1, rank);
  expectNext(q, "ALERT_START", 130);
  expectEmpty(q);
}

void test_pleine_pushLatest_oublie_le_plus_ancien_et_saute_son_rang(void) {
  EventQueue q(memory);
  q.begin(false);
  for (uint32_t i = 0; i < EventQueueMemory::CAPACITY; i++) TEST_ASSERT_TRUE(q.pushLatest("ALARM_ON", i));
  TEST_ASSERT_FALSE(q.pushLatest("ALERT_START", 1000));
  PendingEvent e;
  uint32_t rank;
  TEST_ASSERT_TRUE(q.oldest(e, rank));
  TEST_ASSERT_EQUAL_UINT32(1, rank);
  for (uint32_t i = 1; i < EventQueueMemory::CAPACITY; i++) expectNext(q, "ALARM_ON", i);
  expectNext(q, "ALERT_START", 1000);
  expectEmpty(q);
}

void test_serie_et_rangs_passent_un_redemarrage_et_changent_apres_une_coupure(void) {
  EventQueue before(memory);
  before.begin(false, 7);
  before.push("ALARM_ON", 90);
  before.push("ALARM_OFF", 95);
  expectNext(before, "ALARM_ON", 90);
  EventQueue after(memory);
  after.begin(true, 8);
  PendingEvent e;
  uint32_t rank;
  TEST_ASSERT_EQUAL_UINT32(7, after.series());
  TEST_ASSERT_TRUE(after.oldest(e, rank));
  TEST_ASSERT_EQUAL_UINT32(1, rank);
  EventQueue cold(memory);
  cold.begin(false, 9);
  TEST_ASSERT_EQUAL_UINT32(9, cold.series());
  cold.push("ALARM_ON", 1);
  TEST_ASSERT_TRUE(cold.oldest(e, rank));
  TEST_ASSERT_EQUAL_UINT32(0, rank);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_rend_dans_l_ordre_une_fois_chacun);
  RUN_TEST(test_pleine_refuse_le_nouveau_et_garde_les_anciens);
  RUN_TEST(test_se_lit_sans_retirer_du_plus_ancien_au_plus_recent);
  RUN_TEST(test_un_redemarrage_sans_coupure_garde_ce_qui_attend);
  RUN_TEST(test_une_mise_sous_tension_vide_la_file);
  RUN_TEST(test_une_memoire_illisible_vide_la_file);
  RUN_TEST(test_un_nom_trop_long_est_coupe);
  RUN_TEST(test_le_plus_ancien_ne_sort_qu_avec_son_rang);
  RUN_TEST(test_pleine_pushLatest_oublie_le_plus_ancien_et_saute_son_rang);
  RUN_TEST(test_serie_et_rangs_passent_un_redemarrage_et_changent_apres_une_coupure);
  return UNITY_END();
}
