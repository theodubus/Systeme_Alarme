#ifndef SDMANAGER_H
#define SDMANAGER_H

#include <Arduino.h>
#include <SPI.h>
#include <SdFat.h>

#define SD_CS_PIN   17
#define SD_MOSI     23
#define SD_MISO     19
#define SD_SCK      18

class SDManager {
  public:
    static bool setupSD();
    static void writeDetectionEvent(const String& event, time_t at);
    static bool isSD_OK();
    static void checkSD();

    // Lecture streaming
    static bool openForReading(const String& fromDate, const String& toDate);
    static bool readNextEvent(String& outTs, String& outEv, long& outT);
    static void closeReader();

  private:
    static SdFat    sd;
    static SPIClass spi;
    static bool     initialized;

    static SdFile   _logsRoot;   // /logs/ ouvert pendant la lecture
    static SdFile   _logsDir;    // dossier mensuel courant
    static SdFile   _readFile;   // fichier courant
    static String   _rFrom, _rTo;

    static bool   mount();
    static String getFileName(time_t at);
    static String currentDateStr();
    static bool   openNextMonth();
    static bool   openNextFile();
};

#endif
