#pragma once
#include <map>
#include <string>
#include <cstdint>
extern std::map<std::string, uint32_t> g_nvs; extern int g_nvs_writes;
extern std::map<int, unsigned long> g_state_at;  // instant du dernier passage à chaque état, vu par sa sauvegarde
extern unsigned long g_millis;
class Preferences {
 public:
  bool begin(const char*, bool) { return true; }
  uint8_t getUChar(const char* k, uint8_t d) { auto it = g_nvs.find(k); return it == g_nvs.end() ? d : it->second; }
  uint32_t getUInt(const char* k, uint32_t d) { auto it = g_nvs.find(k); return it == g_nvs.end() ? d : it->second; }
  size_t getBytes(const char* k, void* out, size_t max) {
    auto it = bytes().find(k);
    if (it == bytes().end() || it->second.size() > max) return 0;
    it->second.copy(static_cast<char*>(out), max);
    return it->second.size();
  }
  size_t putBytes(const char* k, const void* v, size_t size) { bytes()[k].assign(static_cast<const char*>(v), size); return size; }
  void end() {}
  static std::map<std::string, std::string>& bytes() { static std::map<std::string, std::string> all; return all; }
  size_t putUInt(const char* k, uint32_t v) { g_nvs[k] = v; g_nvs_writes++; return 4; }
  size_t putUChar(const char* k, uint8_t v) { g_nvs[k] = v; g_nvs_writes++; g_state_at[v] = g_millis; return 1; }
};
