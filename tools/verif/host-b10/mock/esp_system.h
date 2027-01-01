#pragma once
typedef enum { ESP_RST_UNKNOWN, ESP_RST_POWERON, ESP_RST_EXT, ESP_RST_SW, ESP_RST_PANIC, ESP_RST_INT_WDT,
  ESP_RST_TASK_WDT, ESP_RST_WDT, ESP_RST_DEEPSLEEP, ESP_RST_BROWNOUT, ESP_RST_SDIO } esp_reset_reason_t;
extern esp_reset_reason_t g_reason;
inline esp_reset_reason_t esp_reset_reason() { return g_reason; }
// Hasard prévisible : le banc rejoue toujours la même chose
#include <cstddef>
#include <cstdint>
inline uint32_t esp_random() { static uint32_t x = 2463534242u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }
inline void esp_fill_random(void* out, size_t size) { for (size_t i = 0; i < size; i++) static_cast<uint8_t*>(out)[i] = esp_random() >> 8; }
