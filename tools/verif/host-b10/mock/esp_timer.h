#pragma once
// Microsecondes depuis le démarrage, sur 64 bits
#include <cstdint>
extern unsigned long g_millis;
inline int64_t esp_timer_get_time() { return (int64_t)g_millis * 1000; }
