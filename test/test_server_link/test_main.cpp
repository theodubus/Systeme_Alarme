// Tests de la liaison avec le serveur sur hôte : pio test -e native
// Le réseau est un transport simulé qui note ce qui se publie ; l'heure, un argument (ADR-0008). La vraie signature et un vrai
// broker : tools/verif/mqtt/

#include <string.h>
#include <unity.h>

#include <string>
#include <vector>

#include "ServerLink.h"

static const char KEY[] = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
static const char OTHER_KEY[] = "100102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
static const uint32_t DATE = 1797940800;  // 22 décembre 2026, 12 h UTC

struct FakeStore : AlarmStore {
  uint8_t load(uint8_t) override { return DISARMED; }
  void save(uint8_t) override {}
  AlarmDelays loadDelays(AlarmDelays) override { return {30, 45}; }
  void saveDelays(AlarmDelays) override {}
};
struct FakeOutput : AlertOutput {
  void update(bool, uint32_t) override {}
};

struct Sent {
  std::string topic, payload;
  int qos;
  bool retain;
};
struct FakeTransport : LinkTransport {
  std::vector<Sent> sent;
  std::vector<std::string> subscribed;
  bool broken = false;
  int id = 0;
  int publish(const char* topic, const char* payload, int qos, bool retain) override {
    if (broken) return -1;
    sent.push_back({topic, payload, qos, retain});
    return qos ? ++id : 0;
  }
  bool subscribe(const char* topic) override {
    if (broken) return false;
    subscribed.push_back(topic);
    return true;
  }
};

// Hasard prévisible, et une fausse signature qui dépend de chaque octet de la clé et du texte
static uint8_t randomByte;
static void fakeRandom(void* out, size_t size) {
  for (size_t i = 0; i < size; i++) static_cast<uint8_t*>(out)[i] = randomByte++;
}
static bool fakeHmac(const uint8_t* key, size_t keySize, const char* data, size_t size, uint8_t mac[32]) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < 32; i++) {
    for (size_t k = 0; k < keySize; k++) h = (h ^ key[k]) * 16777619u;
    for (size_t k = 0; k < size; k++) h = (h ^ (uint8_t)data[k]) * 16777619u;
    mac[i] = h >> 24;
  }
  return true;
}
static std::string sign(const std::string& text, const char* keyHex = KEY) {
  uint8_t key[32], mac[32];
  for (int i = 0; i < 32; i++) key[i] = std::stoi(std::string(keyHex + 2 * i, 2), nullptr, 16);
  fakeHmac(key, 32, text.data(), text.size(), mac);
  std::string out = text + " ";
  char hex[3];
  for (int i = 0; i < 32; i++) {
    snprintf(hex, sizeof(hex), "%02x", mac[i]);
    out += hex;
  }
  return out;
}

static EventQueueMemory memory;
static EventQueue* events;
static FakeStore store;
static FakeOutput output;
static FakeTransport net;
static void onEvent(const char* event) { events->pushLatest(event, DATE); }
static Alarm* alarmCore;
static OrderGate* gate;
static ServerLink* serverLink;

static LinkTime at(uint32_t ms, uint32_t date = DATE) { return {ms, ms / 1000, date}; }
static void rebuild(bool keep, const char* key = KEY) {
  delete serverLink; delete gate; delete alarmCore; delete events;
  events = new EventQueue(memory);
  events->begin(keep, 0xabcd);
  alarmCore = new Alarm(store, output, onEvent);
  alarmCore->begin(0);
  gate = new OrderGate(key, fakeRandom, fakeHmac);
  serverLink = new ServerLink(*alarmCore, *events, *gate, net);
}
void setUp(void) {
  randomByte = 0;
  net = FakeTransport();
  rebuild(false);
}
void tearDown(void) {}

static std::vector<Sent> on(const char* topic) {
  std::vector<Sent> out;
  for (auto& s : net.sent) if (s.topic == topic) out.push_back(s);
  return out;
}
static void connect(uint32_t ms) {
  serverLink->connected(ms);
  serverLink->update(at(ms));
}
static OrderResult give(const std::string& text, uint32_t ms) {
  Order o;
  return serverLink->order(text.data(), text.size(), at(ms), o);
}
static OrderResult check(const std::string& text, uint32_t ms) {
  Order o;
  return gate->check(text.data(), text.size(), ms, o);
}
static std::string challenge() { return gate->challenge(); }
#define EXPECT_STR(expected, actual) TEST_ASSERT_EQUAL_STRING(expected, std::string(actual).c_str())

// --- L'ordre ---

void test_un_ordre_bien_signe_agit_une_fois(void) {
  connect(1000);
  std::string first = challenge(), arm = sign("ARM " + first);
  TEST_ASSERT_EQUAL(ORDER_OK, give(arm, 2000));
  TEST_ASSERT_EQUAL(ARMING, alarmCore->state());
  TEST_ASSERT_TRUE(challenge() != first);
  EXPECT_STR(("{\"signature\":\"" + arm.substr(arm.size() - 64) + "\",\"result\":\"OK\"}").c_str(), on(TOPIC_REPLY).back().payload);
  TEST_ASSERT_FALSE(on(TOPIC_REPLY).back().retain);
  TEST_ASSERT_EQUAL(ORDER_OK, give(sign("DISARM " + challenge()), 3000));
  TEST_ASSERT_EQUAL(DISARMED, alarmCore->state());
  TEST_ASSERT_EQUAL(ORDER_STALE, give(arm, 3001));  // rejoué
  TEST_ASSERT_EQUAL(DISARMED, alarmCore->state());
}

// Armer et désarmer au même instant, donc sur le même défi : le premier arrivé agit, l'autre sait qu'il est à refaire
void test_deux_ordres_sur_le_meme_defi_ont_chacun_leur_reponse(void) {
  connect(1000);
  std::string arm = sign("ARM " + challenge()), disarm = sign("DISARM " + challenge());
  give(arm, 1001);
  give(disarm, 1002);
  TEST_ASSERT_EQUAL(ARMING, alarmCore->state());
  TEST_ASSERT_TRUE(on(TOPIC_REPLY)[0].payload.find(arm.substr(arm.size() - 64) + "\",\"result\":\"OK\"") != std::string::npos);
  TEST_ASSERT_TRUE(on(TOPIC_REPLY)[1].payload.find(disarm.substr(disarm.size() - 64) + "\",\"result\":\"STALE\"") != std::string::npos);
}

void test_un_ordre_retenu_plus_de_20_s_est_perime(void) {
  connect(1000);
  std::string disarm = sign("DISARM " + challenge());
  alarmCore->arm(1000);
  TEST_ASSERT_EQUAL(ORDER_OK, check(disarm, 20999));
  TEST_ASSERT_EQUAL(ORDER_STALE, check(disarm, 21000));  // même si rien n'a tourné pour changer le défi
  serverLink->update(at(21000));
  TEST_ASSERT_EQUAL(ORDER_STALE, give(disarm, 21001));
  TEST_ASSERT_EQUAL(ARMING, alarmCore->state());
}

void test_une_reconnexion_perime_les_ordres_d_avant(void) {
  connect(1000);
  std::string disarm = sign("DISARM " + challenge());
  serverLink->disconnected();
  connect(2000);
  TEST_ASSERT_EQUAL(ORDER_STALE, give(disarm, 2001));
}

void test_un_ordre_faux_est_refuse_sans_changer_le_defi(void) {
  connect(1000);
  alarmCore->arm(1000);
  std::string before = challenge(), good = sign("DISARM " + before);
  TEST_ASSERT_EQUAL(ORDER_SIGNATURE, give(sign("DISARM " + before, OTHER_KEY), 1001));
  // Chaque caractère changé, l'un après l'autre : action, défi, signature
  for (size_t i = 0; i < good.size(); i++) {
    std::string bad = good;
    bad[i] = bad[i] == '0' ? '1' : '0';
    OrderResult r = give(bad, 1002);
    TEST_ASSERT_TRUE_MESSAGE(r == ORDER_SIGNATURE || r == ORDER_FORMAT, bad.c_str());
  }
  TEST_ASSERT_EQUAL(ARMING, alarmCore->state());
  EXPECT_STR(before.c_str(), challenge());
  TEST_ASSERT_EQUAL(ORDER_OK, give(good, 1003));
}

void test_un_ordre_mal_forme_est_refuse(void) {
  connect(1000);
  std::string c = challenge(), good = sign("ARM " + c);
  std::string upper = good;
  for (char& ch : upper) ch = toupper(ch);
  const std::string bad[] = {"", " ", "ARM", "ARM " + c, good.substr(1 + 3), good + " ", good.substr(0, good.size() - 1), upper,
                             std::string(ORDER_MAX + 1, 'a'), std::string("A\0M", 3) + good.substr(3), "A\nM" + good.substr(3),
                             sign(std::string(ORDER_MAX, 'A') + " " + c)};
  for (auto& b : bad) TEST_ASSERT_EQUAL_MESSAGE(ORDER_FORMAT, give(b, 1001), b.c_str());
  TEST_ASSERT_EQUAL(DISARMED, alarmCore->state());
  EXPECT_STR("{\"signature\":\"\",\"result\":\"FORMAT\"}", on(TOPIC_REPLY).back().payload);
}

void test_une_action_inconnue_ne_consomme_pas_le_defi(void) {
  connect(1000);
  std::string before = challenge();
  TEST_ASSERT_EQUAL(ORDER_ACTION, give(sign("SIREN_OFF " + before), 1001));
  TEST_ASSERT_EQUAL(ORDER_ACTION, give(sign("DISARM  " + before), 1001));
  EXPECT_STR(before.c_str(), challenge());
}

// --- Les délais (T-0015) ---

static bool delaysAre(uint32_t entryS, uint32_t exitS) {
  AlarmDelays d = alarmCore->delays();
  return d.entryS == entryS && d.exitS == exitS;
}

void test_un_ordre_signe_regle_les_deux_delais_une_fois(void) {
  connect(1000);
  std::string set = sign("DELAYS 60 0 " + challenge());
  TEST_ASSERT_EQUAL(ORDER_SIGNATURE, give(sign("DELAYS 60 0 " + challenge(), OTHER_KEY), 1001));
  TEST_ASSERT_TRUE(delaysAre(30, 45));
  TEST_ASSERT_EQUAL(ORDER_OK, give(set, 1002));
  TEST_ASSERT_TRUE(delaysAre(60, 0));
  serverLink->update(at(1050));  // l'état suivant les donne, avec un défi neuf
  TEST_ASSERT_TRUE(on(TOPIC_STATE).back().payload.find("\"entryDelay\":60,\"exitDelay\":0,") != std::string::npos);
  TEST_ASSERT_TRUE(on(TOPIC_STATE).back().payload.find(challenge()) != std::string::npos);
  TEST_ASSERT_EQUAL(ORDER_OK, give(sign("DELAYS 10 120 " + challenge()), 1060));
  TEST_ASSERT_EQUAL(ORDER_STALE, give(set, 1061));  // rejoué : il ne raccourcit plus rien
  TEST_ASSERT_TRUE(delaysAre(10, 120));
}

void test_un_delai_hors_bornes_est_refuse_et_le_dit(void) {
  connect(1000);
  std::string before = challenge();
  for (const char* bad : {"DELAYS 9 45", "DELAYS 121 45", "DELAYS 30 121", "DELAYS 0 0", "DELAYS 9999 9999"}) {
    TEST_ASSERT_EQUAL_MESSAGE(ORDER_BOUNDS, give(sign(std::string(bad) + " " + before), 1001), bad);
    TEST_ASSERT_TRUE_MESSAGE(delaysAre(30, 45), bad);
  }
  TEST_ASSERT_TRUE(on(TOPIC_REPLY).back().payload.find("\"result\":\"BOUNDS\"") != std::string::npos);
  EXPECT_STR(before.c_str(), challenge());
}

void test_des_delais_mal_ecrits_ne_reglent_rien(void) {
  connect(1000);
  // 4294967341 et 65581 valent 45, une fois tronqués à 32 ou à 16 bits
  for (const char* bad : {"DELAYS", "DELAYS ", "DELAYS 45", "DELAYS 45 ", "DELAYS 45 60 70", "DELAYS 45 60 ", "DELAYS  45 60", "DELAYS 45  60", "DELAYS -45 60",
                          "DELAYS 45 60s", "DELAYS 45,60", "DELAYS45 60", "DELAY 45 60", "delays 45 60", "DELAYS 4294967341 60", "DELAYS 65581 60", "DELAYS 00045 60"}) {
    TEST_ASSERT_EQUAL_MESSAGE(ORDER_ACTION, give(sign(std::string(bad) + " " + challenge()), 1001), bad);
    TEST_ASSERT_TRUE_MESSAGE(delaysAre(30, 45), bad);
  }
}

void test_sans_cle_aucun_ordre_mais_l_etat_sort(void) {
  const std::string keys[] = {"", "changeme", std::string(KEY, 63), std::string(KEY) + "0", std::string(KEY, 63) + "g"};
  for (auto& k : keys) {
    net = FakeTransport();
    rebuild(false, k.c_str());
    TEST_ASSERT_FALSE(gate->enabled());
    connect(1000);
    TEST_ASSERT_EQUAL(ORDER_DISABLED, give(sign("ARM " + challenge()), 1001));
    TEST_ASSERT_EQUAL(DISARMED, alarmCore->state());
    TEST_ASSERT_TRUE(on(TOPIC_STATE)[0].payload.find("\"challenge\":\"\"") != std::string::npos);
  }
}

void test_nom_de_chaque_resultat(void) {
  const char* names[] = {"OK", "STALE", "SIGNATURE", "FORMAT", "ACTION", "DISABLED"};
  for (int r = ORDER_OK; r <= ORDER_DISABLED; r++) TEST_ASSERT_EQUAL_STRING(names[r], orderResultCode((OrderResult)r));
  TEST_ASSERT_EQUAL_STRING("BOUNDS", orderResultCode(ORDER_BOUNDS));
}

// --- L'état et la présence ---

// Le plus long de chaque message tient dans la mémoire que ServerLink lui réserve
void test_les_messages_les_plus_longs_ne_sont_pas_coupes(void) {
  char json[300];
  TEST_ASSERT_LESS_THAN(200, formatState(json, sizeof(json), DISARMED, 120, {120, 120}, UINT32_MAX, std::string(CHALLENGE_HEX, 'f').c_str()));
  TEST_ASSERT_LESS_THAN(128, formatEvent(json, sizeof(json), {"QUINZE_LETTRES_", 1}, UINT32_MAX, UINT32_MAX, {0, UINT32_MAX, 0}));
  EXPECT_STR("{\"id\":\"ffffffff-4294967295\",\"e\":\"QUINZE_LETTRES_\",\"t\":null,\"age\":4294967294}", json);
  TEST_ASSERT_TRUE(formatEvent(json, 20, {"ALARM_ON", DATE}, 1, 0, at(0)) >= 20);  // trop petit : dit, sans déborder
}

void test_a_la_connexion_s_abonne_puis_se_dit_en_ligne_puis_donne_l_etat(void) {
  serverLink->update(at(500));
  TEST_ASSERT_EQUAL(0, net.sent.size());  // rien avant la connexion
  net.broken = true;
  connect(1000);
  net.broken = false;
  serverLink->update(at(1050));
  TEST_ASSERT_EQUAL(1, net.subscribed.size());
  EXPECT_STR(TOPIC_ORDER, net.subscribed[0]);
  TEST_ASSERT_EQUAL(2, net.sent.size());
  EXPECT_STR(TOPIC_PRESENCE, net.sent[0].topic);
  EXPECT_STR("online", net.sent[0].payload);
  TEST_ASSERT_TRUE(net.sent[0].retain && net.sent[1].retain);
  TEST_ASSERT_EQUAL(0, net.sent[1].qos);
  EXPECT_STR(("{\"state\":\"DISARMED\",\"countdown\":0,\"entryDelay\":30,\"exitDelay\":45,\"t\":1797940800,\"challenge\":\"" + challenge() + "\"}").c_str(),
             net.sent[1].payload);
}

void test_l_etat_part_a_chaque_changement_et_toutes_les_20_s(void) {
  connect(1000);
  for (uint32_t ms = 1050; ms < 11000; ms += 50) serverLink->update(at(ms));
  TEST_ASSERT_EQUAL(1, on(TOPIC_STATE).size());
  alarmCore->arm(11000);
  serverLink->update(at(12000));
  TEST_ASSERT_EQUAL(2, on(TOPIC_STATE).size());
  TEST_ASSERT_TRUE(on(TOPIC_STATE)[1].payload.find("\"state\":\"ARMING\",\"countdown\":44") == 1);
  std::string before = challenge();
  serverLink->update(at(21000));
  TEST_ASSERT_EQUAL(3, on(TOPIC_STATE).size());
  TEST_ASSERT_TRUE(challenge() != before && on(TOPIC_STATE)[2].payload.find(challenge()) != std::string::npos);
  alarmCore->setDelays(60, 0);
  serverLink->update(at(21050));
  TEST_ASSERT_TRUE(on(TOPIC_STATE).back().payload.find("\"entryDelay\":60,\"exitDelay\":0") != std::string::npos);
}

void test_un_etat_qui_n_est_pas_parti_repart(void) {
  connect(1000);
  alarmCore->arm(1000);
  net.broken = true;
  serverLink->update(at(1050));
  net.broken = false;
  serverLink->update(at(1100));
  TEST_ASSERT_EQUAL(2, on(TOPIC_STATE).size());
  TEST_ASSERT_TRUE(on(TOPIC_STATE)[1].payload.find("ARMING") != std::string::npos);
}

void test_l_heure_inconnue_se_dit(void) {
  serverLink->connected(1000);
  serverLink->update(at(1000, 0));
  TEST_ASSERT_TRUE(on(TOPIC_STATE)[0].payload.find("\"t\":null") != std::string::npos);
}

// --- Les événements ---

void test_les_evenements_partent_un_a_un_dans_l_ordre(void) {
  alarmCore->arm(0);
  alarmCore->disarm();  // avant la connexion : ils attendent
  connect(1000);
  serverLink->update(at(1050));
  TEST_ASSERT_EQUAL(1, on(TOPIC_EVENT).size());
  EXPECT_STR("{\"id\":\"0000abcd-0\",\"e\":\"ALARM_ON\",\"t\":1797940800}", on(TOPIC_EVENT)[0].payload);
  TEST_ASSERT_EQUAL(1, on(TOPIC_EVENT)[0].qos);
  TEST_ASSERT_FALSE(on(TOPIC_EVENT)[0].retain);
  serverLink->acknowledged(77);  // pas le sien
  serverLink->update(at(1100));
  TEST_ASSERT_EQUAL(1, on(TOPIC_EVENT).size());
  serverLink->acknowledged(1);
  serverLink->update(at(1150));
  EXPECT_STR("{\"id\":\"0000abcd-1\",\"e\":\"ALARM_OFF\",\"t\":1797940800}", on(TOPIC_EVENT)[1].payload);
  serverLink->acknowledged(2);
  serverLink->acknowledged(2);
  for (uint32_t ms = 1200; ms < 100000; ms += 50) serverLink->update(at(ms));
  TEST_ASSERT_EQUAL(2, on(TOPIC_EVENT).size());
}

void test_sans_accuse_l_evenement_reste_et_repart_avec_le_meme_id(void) {
  alarmCore->arm(0);
  connect(1000);
  serverLink->disconnected();
  connect(10000);  // le client MQTT le renvoie lui-même : pas de doublon
  for (uint32_t ms = 10000; ms < 1000 + EVENT_RETRY_MS; ms += 50) serverLink->update(at(ms));
  TEST_ASSERT_EQUAL(1, on(TOPIC_EVENT).size());
  serverLink->update(at(1000 + EVENT_RETRY_MS));
  TEST_ASSERT_EQUAL(2, on(TOPIC_EVENT).size());
  EXPECT_STR(on(TOPIC_EVENT)[0].payload.c_str(), on(TOPIC_EVENT)[1].payload);
  serverLink->acknowledged(2);
  PendingEvent e;
  TEST_ASSERT_FALSE(events->peek(0, e));
}

void test_un_redemarrage_garde_l_evenement_et_son_id(void) {
  alarmCore->arm(0);
  alarmCore->disarm();
  connect(1000);
  serverLink->acknowledged(1);
  rebuild(true);
  connect(1000);
  TEST_ASSERT_TRUE(on(TOPIC_EVENT).back().payload.find("\"id\":\"0000abcd-1\",\"e\":\"ALARM_OFF\"") == 1);
}

void test_trop_d_evenements_sans_broker_un_trou_dit_la_perte(void) {
  for (uint32_t i = 0; i < EventQueueMemory::CAPACITY + 3; i++) events->pushLatest(i ? "ALARM_ON" : "ALARM_OFF", DATE);
  connect(1000);
  TEST_ASSERT_TRUE(on(TOPIC_EVENT)[0].payload.find("\"id\":\"0000abcd-3\",\"e\":\"ALARM_ON\"") == 1);
  // Oublié pendant qu'il attendait son accusé : l'accusé n'enlève pas le suivant
  events->pushLatest("ALERT_START", DATE);
  serverLink->acknowledged(1);
  serverLink->update(at(1050));
  TEST_ASSERT_TRUE(on(TOPIC_EVENT)[1].payload.find("\"id\":\"0000abcd-4\"") == 1);
}

void test_un_evenement_sans_date_part_avec_son_age_ou_sa_date_retrouvee(void) {
  events->pushLatest("ALERT_START", 100);  // 100 s après la mise sous tension
  serverLink->connected(160000);
  serverLink->update(at(160000, 0));
  EXPECT_STR("{\"id\":\"0000abcd-0\",\"e\":\"ALERT_START\",\"t\":null,\"age\":60}", on(TOPIC_EVENT)[0].payload);
  serverLink->update(at(160000 + EVENT_RETRY_MS));
  EXPECT_STR("{\"id\":\"0000abcd-0\",\"e\":\"ALERT_START\",\"t\":1797940705}", on(TOPIC_EVENT)[1].payload);  // 95 s plus tôt
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_un_ordre_bien_signe_agit_une_fois);
  RUN_TEST(test_deux_ordres_sur_le_meme_defi_ont_chacun_leur_reponse);
  RUN_TEST(test_un_ordre_retenu_plus_de_20_s_est_perime);
  RUN_TEST(test_une_reconnexion_perime_les_ordres_d_avant);
  RUN_TEST(test_un_ordre_faux_est_refuse_sans_changer_le_defi);
  RUN_TEST(test_un_ordre_mal_forme_est_refuse);
  RUN_TEST(test_une_action_inconnue_ne_consomme_pas_le_defi);
  RUN_TEST(test_un_ordre_signe_regle_les_deux_delais_une_fois);
  RUN_TEST(test_un_delai_hors_bornes_est_refuse_et_le_dit);
  RUN_TEST(test_des_delais_mal_ecrits_ne_reglent_rien);
  RUN_TEST(test_sans_cle_aucun_ordre_mais_l_etat_sort);
  RUN_TEST(test_nom_de_chaque_resultat);
  RUN_TEST(test_les_messages_les_plus_longs_ne_sont_pas_coupes);
  RUN_TEST(test_a_la_connexion_s_abonne_puis_se_dit_en_ligne_puis_donne_l_etat);
  RUN_TEST(test_l_etat_part_a_chaque_changement_et_toutes_les_20_s);
  RUN_TEST(test_un_etat_qui_n_est_pas_parti_repart);
  RUN_TEST(test_l_heure_inconnue_se_dit);
  RUN_TEST(test_les_evenements_partent_un_a_un_dans_l_ordre);
  RUN_TEST(test_sans_accuse_l_evenement_reste_et_repart_avec_le_meme_id);
  RUN_TEST(test_un_redemarrage_garde_l_evenement_et_son_id);
  RUN_TEST(test_trop_d_evenements_sans_broker_un_trou_dit_la_perte);
  RUN_TEST(test_un_evenement_sans_date_part_avec_son_age_ou_sa_date_retrouvee);
  return UNITY_END();
}
