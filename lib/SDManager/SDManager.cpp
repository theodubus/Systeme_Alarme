#include "SDManager.h"
#include "TimeManager.h"

SdFat    SDManager::sd;
SPIClass SDManager::spi      = SPIClass(VSPI);
bool     SDManager::initialized = false;

SdFile   SDManager::_logsRoot;
SdFile   SDManager::_logsDir;
SdFile   SDManager::_readFile;
String   SDManager::_rFrom = "";
String   SDManager::_rTo   = "";

// --- Helpers ---

String SDManager::currentDateStr() {
  struct tm ti;
  getLocalTime(&ti);
  char buf[11];
  strftime(buf, sizeof(buf), "%Y-%m-%d", &ti);
  return String(buf);
}

// Le fichier du jour de l'événement, même s'il s'écrit après minuit
String SDManager::getFileName(time_t at) {
  struct tm ti;
  localtime_r(&at, &ti);
  char buf[40];
  strftime(buf, sizeof(buf), "/logs/%Y-%m/%Y-%m-%d.txt", &ti);
  return String(buf);
}

static void ensureDir(SdFat& sd, const char* path) {
  if (!sd.exists(path)) sd.mkdir(path);
}

// --- Init / check ---

// Un essai de montage. Sans carte, il bloque 2 s, 2,9 s au plus (SD_INIT_TIMEOUT de SdFat 2.2.3)
bool SDManager::mount() {
  spi.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS_PIN);
  SdSpiConfig cfg(SD_CS_PIN, DEDICATED_SPI, SD_SCK_MHZ(1), &spi);
  initialized = sd.begin(cfg);
  if (initialized) ensureDir(sd, "/logs");
  return initialized;
}

// Un seul essai au démarrage : checkSD() retente ensuite, toutes les 30 s
bool SDManager::setupSD() {
  Serial.println("[SD] Initialisation...");
  if (mount()) Serial.println("[SD] OK");
  else         Serial.printf("[SD] Echec initialisation - code %d\n", sd.sdErrorCode());
  return initialized;
}

bool SDManager::isSD_OK() {
  if (!initialized) return false;
  if (!sd.card() || sd.card()->errorCode()) return false;
  return true;
}

void SDManager::checkSD() {
  if (isSD_OK()) return;
  Serial.println("[SD] Reconnexion...");
  mount();
  Serial.println(initialized ? "[SD] Reconnectee" : "[SD] Echec reconnexion");
}

// --- Ecriture ---

void SDManager::writeDetectionEvent(const String& event, time_t at) {
  if (!isSD_OK()) {
    Serial.println("[SD] Non disponible");
    return;
  }
  String filename = getFileName(at);
  String monthDir = filename.substring(0, 13); // "/logs/YYYY-MM"
  ensureDir(sd, monthDir.c_str());

  SdFile f;
  if (f.open(filename.c_str(), O_WRONLY | O_CREAT | O_AT_END)) {
    f.print(formatTime(at)); f.print(";");
    f.print(event);          f.print(";");
    f.println((long)at);
    f.close();
    Serial.printf("[SD] %s -> %s\n", event.c_str(), filename.c_str());
  } else {
    Serial.printf("[SD] Erreur ouverture %s\n", filename.c_str());
  }
}

// --- Lecture streaming ---

// Ouvre le prochain fichier .txt dans le dossier mensuel courant (_logsDir)
bool SDManager::openNextFile() {
  _readFile.close();
  SdFile entry;
  while (entry.openNext(&_logsDir, O_RDONLY)) {
    char name[20];
    entry.getName(name, sizeof(name));
    entry.close();

    String sname = String(name);
    if (sname.length() != 14 || !sname.endsWith(".txt")) continue;

    String fileDate = sname.substring(0, 10); // YYYY-MM-DD
    if (!_rFrom.isEmpty() && fileDate < _rFrom.substring(0, 10)) continue;
    if (!_rTo.isEmpty()   && fileDate > _rTo.substring(0, 10))   continue;

    char dirName[10];
    _logsDir.getName(dirName, sizeof(dirName));
    String path = "/logs/" + String(dirName) + "/" + sname;
    if (_readFile.open(path.c_str(), O_RDONLY)) return true;
  }
  return false;
}

// Ouvre le prochain dossier mensuel dans _logsRoot qui est dans la plage demandée
bool SDManager::openNextMonth() {
  _logsDir.close();
  String fromMonth = _rFrom.isEmpty() ? "0000-00" : _rFrom.substring(0, 7);
  String toMonth   = _rTo.isEmpty()   ? "9999-99" : _rTo.substring(0, 7);

  SdFile entry;
  while (entry.openNext(&_logsRoot, O_RDONLY)) {
    if (!entry.isDir()) { entry.close(); continue; }
    char mname[10];
    entry.getName(mname, sizeof(mname));
    entry.close(); // libère le handle, la position dans _logsRoot est déjà avancée

    String sm = String(mname); // YYYY-MM
    if (sm.length() != 7) continue;
    if (sm < fromMonth || sm > toMonth) continue;

    String path = "/logs/" + sm;
    if (!_logsDir.open(path.c_str(), O_RDONLY)) continue;
    if (openNextFile()) return true;
    // Aucun fichier de la plage dans ce mois : passer au mois suivant
    _logsDir.close();
  }
  return false;
}

bool SDManager::openForReading(const String& fromDate, const String& toDate) {
  if (!isSD_OK()) return false;
  _readFile.close();
  _logsDir.close();
  _logsRoot.close();

  _rFrom = fromDate;
  _rTo   = toDate.isEmpty() ? currentDateStr() : toDate;

  if (!_logsRoot.open("/logs", O_RDONLY)) {
    Serial.println("[SD] Impossible d'ouvrir /logs");
    return false;
  }

  return openNextMonth();
}

bool SDManager::readNextEvent(String& outTs, String& outEv, long& outT) {
  char buf[80];
  while (true) {
    if (!_readFile.isOpen()) return false;

    int len = _readFile.fgets(buf, sizeof(buf));
    if (len <= 0) {
      // Fin du fichier → prochain fichier du mois
      if (!openNextFile()) {
        // Fin du mois → mois suivant
        if (!openNextMonth()) return false;
      }
      continue;
    }

    String line = String(buf);
    line.trim();
    if (line.isEmpty()) continue;

    int s1 = line.indexOf(';');
    int s2 = line.lastIndexOf(';');
    if (s1 < 0 || s2 == s1) continue;

    outTs = line.substring(0, s1);
    outEv = line.substring(s1 + 1, s2);
    outT  = line.substring(s2 + 1).toInt();

    String d = outTs.substring(0, 10);
    if (!_rFrom.isEmpty() && d < _rFrom) continue;
    if (!_rTo.isEmpty()   && d > _rTo)   return false;

    return true;
  }
}

void SDManager::closeReader() {
  _readFile.close();
  _logsDir.close();
  _logsRoot.close();
}
