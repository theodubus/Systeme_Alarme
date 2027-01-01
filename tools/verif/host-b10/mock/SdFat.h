#pragma once
// Carte SD simulée, sous le vrai lib/SDManager : présente ou non, avec la durée d'un essai sans carte ; ce qui s'y
// écrit reste en mémoire (g_card.files). La lecture n'est pas simulée : un historique relu est vide
#include <Arduino.h>
#include <SPI.h>
#include <fcntl.h>
#include <map>
#include <string>
#define O_AT_END O_APPEND
#define DEDICATED_SPI 0
#define SD_SCK_MHZ(m) (m)
struct CardMock {
  bool present = false; unsigned long absentMs = 0;  // carte absente : durée d'un essai
  int begins = 0; unsigned long beginAt = 0; bool watchedAtBegin = false;       // essais, et watchdog armé pendant le dernier
  std::map<std::string, std::string> files;
};
extern CardMock g_card;
bool bancWatched();  // driver.cpp : la tâche courante est surveillée par le watchdog
struct SdSpiConfig { SdSpiConfig(int, int, int, SPIClass*) {} };
struct SdCard { int errorCode() { return g_card.present ? 0 : 1; } };
struct SdFat {
  SdCard card_;
  bool begin(const SdSpiConfig&) {
    g_card.begins++; g_card.watchedAtBegin = bancWatched(); g_card.beginAt = g_millis;
    if (!g_card.present) delay(g_card.absentMs);
    return g_card.present;
  }
  SdCard* card() { return &card_; }
  int sdErrorCode() { return card_.errorCode(); }
  bool exists(const char*) { return true; }
  bool mkdir(const char*) { return true; }
};
struct SdFile {
  std::string path_; bool open_ = false;
  bool open(const char* path, int) { path_ = path; open_ = g_card.present; return open_; }
  bool openNext(SdFile*, int) { return false; }
  bool isOpen() { return open_; }
  bool isDir() { return false; }
  void getName(char* out, size_t n) { if (n) out[0] = 0; }
  int fgets(char*, int) { return 0; }
  void close() { open_ = false; }
  void print(const std::string& s) { g_card.files[path_] += s; }
  void println(long v) { g_card.files[path_] += std::to_string(v) + "\n"; }
};
