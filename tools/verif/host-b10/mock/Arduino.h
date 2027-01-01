#pragma once
// Simulation minimale de l'API Arduino pour exécuter main.cpp sur l'hôte
#include <string>
#include <cctype>
#include <cstdlib>
#include <cstdio>
#include <cstdarg>
#include <cstdint>
#include <ctime>
#include <mutex>
#include <sstream>
#include <freertos/FreeRTOS.h>  // celui du banc, ou celui de tools/verif/mqtt/
// Ce que le projet emploie de la String d'Arduino
struct String : std::string {
  String(const char* s = "") : std::string(s) {}
  String(const std::string& s) : std::string(s) {}
  explicit String(int v) : std::string(std::to_string(v)) {}
  explicit String(long v) : std::string(std::to_string(v)) {}
  explicit String(unsigned v) : std::string(std::to_string(v)) {}
  bool isEmpty() const { return empty(); }
  bool endsWith(const std::string& s) const { return size() >= s.size() && compare(size() - s.size(), s.size(), s) == 0; }
  String substring(size_t from, size_t to = npos) const { return from >= size() ? String() : String(substr(from, to == npos ? npos : to - from)); }
  int indexOf(char c) const { return (int)find(c); }
  int lastIndexOf(char c) const { return (int)rfind(c); }
  long toInt() const { return atol(c_str()); }
  void trim() { while (!empty() && isspace((unsigned char)back())) pop_back(); while (!empty() && isspace((unsigned char)front())) erase(0, 1); }
};
#define PROGMEM
#define INPUT 0
#define OUTPUT 1
#define LOW 0
#define HIGH 1
extern unsigned long g_millis; extern int g_pir; extern int g_led;
inline unsigned long millis() { return g_millis; }
void simWait(unsigned long ms);
inline void delay(unsigned long ms) { simWait(ms); }
inline unsigned long g_led_on_at = 0;  // dernier allumage
inline bool g_led_is_output = false;  // comme sur l'ESP32, une broche pas mise en sortie ne s'allume pas
inline void pinMode(int pin, int mode) { if (pin == 4) g_led_is_output = (mode == OUTPUT); }
inline void digitalWrite(int pin, int v) { if (pin == 4 && g_led_is_output) { if (v && !g_led) g_led_on_at = g_millis; g_led = v; } }
extern unsigned long g_motion_at, g_pir_blocks_ms;  // mouvement à partir de cet instant ; blocage simulé de la lecture
inline int digitalRead(int) {
  if (g_pir_blocks_ms) { unsigned long ms = g_pir_blocks_ms; g_pir_blocks_ms = 0; simWait(ms); }
  return g_pir || g_millis >= g_motion_at;
}
// Heure : driver.cpp remplace time(), que le vrai lib/TimeManager lit ; 1970 tant que le banc ne la règle pas
void configTzTime(const char* tz, const char* server);
inline bool getLocalTime(struct tm* t) { time_t now = time(nullptr); return localtime_r(&now, t) != nullptr; }
struct SerialMock {
  std::string out;  // tout ce qui s'est écrit, pour les scénarios qui le relisent
  std::mutex m;     // tools/verif/mqtt/ a de vrais fils
  void begin(int) {}
  void write(const std::string& s) { std::lock_guard<std::mutex> l(m); out += s; fputs(s.c_str(), stdout); }
  template<class T> void print(const T& v) { std::ostringstream s; s << v; write(s.str()); }
  template<class T> void println(const T& v) { std::ostringstream s; s << v << "\n"; write(s.str()); }
  void println() { write("\n"); }
  void printf(const char* f, ...) {
    char line[256]; va_list a; va_start(a, f); vsnprintf(line, sizeof line, f, a); va_end(a); write(line);
  }
};
extern SerialMock Serial;
