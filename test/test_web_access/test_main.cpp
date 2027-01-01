// Tests de l'accès à la page de l'ESP32 sur hôte : pio test -e native
// Le hasard et la signature sont donnés au module, ici prévisibles ; la mémoire RTC est une variable du test, et un redémarrage un
// module neuf sur la même mémoire (ADR-0014)

#include <string.h>
#include <unity.h>

#include <string>

#include "WebAccess.h"

static const bool HOME = true, AWAY = false;
static const uint8_t SECRET[SESSION_SECRET_BYTES] = {1, 2, 3}, OTHER_SECRET[SESSION_SECRET_BYTES] = {1, 2, 4};
static const WebPassword BOTH[] = {{"l'habituel", false}, {"274613", true}};
static LoginThrottleMemory memory;

static uint8_t randomByte;
static void fakeRandom(void* out, size_t size) {
  for (size_t i = 0; i < size; i++) static_cast<uint8_t*>(out)[i] = randomByte++;
}
// Fausse signature, qui dépend de chaque octet de la clé et du texte
static bool fakeHmac(const uint8_t* key, size_t keySize, const char* data, size_t size, uint8_t mac[32]) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < 32; i++) {
    for (size_t k = 0; k < keySize; k++) h = (h ^ key[k]) * 16777619u;
    for (size_t k = 0; k < size; k++) h = (h ^ (uint8_t)data[k]) * 16777619u;
    mac[i] = h >> 24;
  }
  return true;
}
static bool brokenHmac(const uint8_t*, size_t, const char*, size_t, uint8_t mac[32]) {
  memset(mac, 0, 32);
  return false;
}

// Un ESP32 avec ces mots de passe ; le même secret, un redémarrage
struct Esp32 : WebAccess {
  Esp32(const WebPassword* passwords, size_t count, const uint8_t* secret = SECRET, HmacFn hmac = fakeHmac) : WebAccess(passwords, count, fakeRandom, hmac) {
    begin(secret);
  }
};

void setUp(void) { memset(&memory, 0xA5, sizeof(memory)); }  // mise sous tension : contenu quelconque
void tearDown(void) {}

void test_l_habituel_ouvre_partout_et_sa_session_aussi(void) {
  Esp32 esp32(BOTH, 2);
  for (bool where : {HOME, AWAY}) {
    std::string token = esp32.login("l'habituel", where);
    TEST_ASSERT_TRUE(esp32.session(token, HOME));
    TEST_ASSERT_TRUE(esp32.session(token, AWAY));
  }
}

void test_le_simple_n_ouvre_que_de_la_maison_et_sa_session_aussi(void) {
  Esp32 esp32(BOTH, 2);
  TEST_ASSERT_TRUE(esp32.login("274613", AWAY).empty());
  std::string token = esp32.login("274613", HOME);
  TEST_ASSERT_TRUE(esp32.session(token, HOME));
  TEST_ASSERT_FALSE(esp32.session(token, AWAY));
}

void test_un_mot_de_passe_faux_n_ouvre_rien(void) {
  Esp32 esp32(BOTH, 2);
  // Un début, une suite, une casse, une répétition, un zéro au bout
  for (const std::string& wrong : {std::string("l'habitue"), std::string("l'habituel "), std::string("L'habituel"), std::string("274613274613"),
                                   std::string("l'habituel", 11), std::string("x")}) {
    TEST_ASSERT_TRUE_MESSAGE(esp32.login(wrong, HOME).empty(), wrong.c_str());
  }
}

void test_un_mot_de_passe_vide_n_ouvre_rien(void) {
  const WebPassword noSimple[] = {{"l'habituel", false}, {"", true}}, none[] = {{"", false}, {"", true}};
  Esp32 esp32(noSimple, 2), open(none, 2);
  TEST_ASSERT_TRUE(esp32.login("", HOME).empty());
  TEST_ASSERT_TRUE(open.login("", HOME).empty());
  // Ni par une session signée avec un mot de passe vide
  std::string before = Esp32(BOTH, 2).login("274613", HOME);
  TEST_ASSERT_FALSE(esp32.session(before, HOME));
  uint8_t mac[32];
  std::string forged(32, 'a');
  fakeHmac(SECRET, sizeof(SECRET), forged.data(), forged.size(), mac);
  forged += ".";
  for (uint8_t b : mac) {
    forged += "0123456789abcdef"[b >> 4];
    forged += "0123456789abcdef"[b & 15];
  }
  TEST_ASSERT_FALSE(open.session(forged, HOME));
}

void test_le_meme_mot_de_passe_deux_fois_vaut_partout(void) {
  const WebPassword twice[] = {{"274613", false}, {"274613", true}};
  Esp32 esp32(twice, 2);
  TEST_ASSERT_TRUE(esp32.session(esp32.login("274613", HOME), AWAY));
}

void test_la_session_survit_a_un_redemarrage(void) {
  std::string token = Esp32(BOTH, 2).login("274613", HOME);
  TEST_ASSERT_TRUE(Esp32(BOTH, 2).session(token, HOME));
  TEST_ASSERT_FALSE_MESSAGE(Esp32(BOTH, 2, OTHER_SECRET).session(token, HOME), "un autre ESP32, ou le meme efface");
}

void test_changer_un_mot_de_passe_ne_perime_que_ses_sessions(void) {
  Esp32 before(BOTH, 2);
  std::string usual = before.login("l'habituel", HOME), simple = before.login("274613", HOME);
  const WebPassword changed[] = {{"l'habituel", false}, {"904417", true}};
  Esp32 after(changed, 2);
  TEST_ASSERT_TRUE(after.session(usual, HOME));
  TEST_ASSERT_FALSE(after.session(simple, HOME));
}

void test_un_jeton_change_n_ouvre_rien(void) {
  Esp32 esp32(BOTH, 2);
  std::string token = esp32.login("l'habituel", HOME);
  TEST_ASSERT_EQUAL_UINT32(97, token.size());
  for (size_t i = 0; i < token.size(); i++) {
    std::string wrong = token;
    wrong[i] = wrong[i] == '0' ? '1' : '0';
    TEST_ASSERT_FALSE(esp32.session(wrong, HOME));
  }
  for (const std::string& wrong : {std::string(), token.substr(0, 96), token + "0", token.substr(0, 33)}) TEST_ASSERT_FALSE(esp32.session(wrong, HOME));
}

void test_chaque_connexion_a_son_jeton(void) {
  Esp32 esp32(BOTH, 2);
  TEST_ASSERT_FALSE(esp32.login("l'habituel", HOME) == esp32.login("l'habituel", HOME));
}

void test_sans_cle_ni_signature_rien_ne_s_ouvre(void) {
  WebAccess notStarted(BOTH, 2, fakeRandom, fakeHmac);
  TEST_ASSERT_TRUE(notStarted.login("l'habituel", HOME).empty());
  Esp32 broken(BOTH, 2, SECRET, brokenHmac);
  TEST_ASSERT_TRUE(broken.login("l'habituel", HOME).empty());
  TEST_ASSERT_FALSE(broken.session(std::string(32, '0') + "." + std::string(64, '0'), HOME));
}

// Combien d'essais ratés passent, à cet instant, sans attendre
static uint32_t tries(LoginThrottle& throttle, uint32_t address, uint32_t now) {
  uint32_t n = 0;
  while (n < 1000 && !throttle.wait(address, now)) {
    throttle.failed(address, now);
    n++;
  }
  return n;
}

void test_cinq_essais_puis_un_par_minute(void) {
  LoginThrottle throttle(memory);
  throttle.begin(100);
  TEST_ASSERT_EQUAL_UINT32(5, tries(throttle, 1, 100));
  TEST_ASSERT_EQUAL_UINT32(60, throttle.wait(1, 100));
  TEST_ASSERT_EQUAL_UINT32(1, throttle.wait(1, 159));
  TEST_ASSERT_EQUAL_UINT32(1, tries(throttle, 1, 160));
  TEST_ASSERT_EQUAL_UINT32(60, throttle.wait(1, 160));
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(5, tries(throttle, 1, 160 + 300), "cinq minutes sans essai : la reserve est pleine");
}

void test_une_adresse_n_en_freine_pas_une_autre(void) {
  LoginThrottle throttle(memory);
  throttle.begin(0);
  tries(throttle, 1, 0);
  TEST_ASSERT_EQUAL_UINT32(0, throttle.wait(2, 0));
  // Même en insistant tout un jour, à elle seule elle ne vide pas la réserve commune
  for (uint32_t now = 0; now < 86400; now++) tries(throttle, 1, now);
  TEST_ASSERT_EQUAL_UINT32(5, tries(throttle, 2, 86400));
}

void test_en_tout_trente_puis_deux_par_minute(void) {
  LoginThrottle throttle(memory);
  throttle.begin(0);
  uint32_t total = 0;
  for (uint32_t address = 1; address <= 200; address++) total += tries(throttle, address, 0);
  TEST_ASSERT_EQUAL_UINT32(30, total);
  TEST_ASSERT_EQUAL_UINT32(30, throttle.wait(1000, 0));
  // Un jour entier, une adresse neuve à chaque essai
  for (uint32_t now = 1; now <= 86400; now++) total += tries(throttle, 1000 + now, now);
  TEST_ASSERT_EQUAL_UINT32(30 + 2880, total);
}

void test_un_redemarrage_ne_rend_pas_d_essais(void) {
  LoginThrottle before(memory);
  before.begin(0);
  tries(before, 1, 0);
  LoginThrottle after(memory);
  after.begin(20);
  TEST_ASSERT_EQUAL_UINT32(40, after.wait(1, 20));
}

void test_une_horloge_repartie_de_zero_n_enferme_personne(void) {
  LoginThrottle before(memory);
  before.begin(0);
  tries(before, 1, 100000);
  LoginThrottle after(memory);
  after.begin(5);
  TEST_ASSERT_EQUAL_UINT32(0, after.wait(1, 5));
}

void test_une_memoire_abimee_repart_d_une_reserve_pleine(void) {
  LoginThrottle before(memory);
  before.begin(0);
  tries(before, 1, 0);
  memory.byAddress[3].address ^= 1;
  LoginThrottle after(memory);
  after.begin(1);
  TEST_ASSERT_EQUAL_UINT32(0, after.wait(1, 1));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_l_habituel_ouvre_partout_et_sa_session_aussi);
  RUN_TEST(test_le_simple_n_ouvre_que_de_la_maison_et_sa_session_aussi);
  RUN_TEST(test_un_mot_de_passe_faux_n_ouvre_rien);
  RUN_TEST(test_un_mot_de_passe_vide_n_ouvre_rien);
  RUN_TEST(test_le_meme_mot_de_passe_deux_fois_vaut_partout);
  RUN_TEST(test_la_session_survit_a_un_redemarrage);
  RUN_TEST(test_changer_un_mot_de_passe_ne_perime_que_ses_sessions);
  RUN_TEST(test_un_jeton_change_n_ouvre_rien);
  RUN_TEST(test_chaque_connexion_a_son_jeton);
  RUN_TEST(test_sans_cle_ni_signature_rien_ne_s_ouvre);
  RUN_TEST(test_cinq_essais_puis_un_par_minute);
  RUN_TEST(test_une_adresse_n_en_freine_pas_une_autre);
  RUN_TEST(test_en_tout_trente_puis_deux_par_minute);
  RUN_TEST(test_un_redemarrage_ne_rend_pas_d_essais);
  RUN_TEST(test_une_horloge_repartie_de_zero_n_enferme_personne);
  RUN_TEST(test_une_memoire_abimee_repart_d_une_reserve_pleine);
  return UNITY_END();
}
