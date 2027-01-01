#pragma once
// Watchdog de tâche simulé : expire si une tâche surveillée n'a pas appelé esp_task_wdt_reset() depuis le délai.
// simWait() le relit à chaque échéance et coupe loop() là où l'ESP32 redémarrerait
#include <map>
#include "freertos/FreeRTOS.h"
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_FOUND 0x105
struct WdtMock { uint32_t timeoutS = 0; bool panic = false; std::map<TaskHandle_t, unsigned long> last; bool expired = false; };
extern WdtMock g_wdt;
inline bool wdtExpired() {
  for (auto& t : g_wdt.last) if (g_millis - t.second >= g_wdt.timeoutS * 1000UL) g_wdt.expired = true;
  return g_wdt.expired;
}
inline esp_err_t esp_task_wdt_init(uint32_t timeoutS, bool panic) { g_wdt.timeoutS = timeoutS; g_wdt.panic = panic; return ESP_OK; }
inline esp_err_t esp_task_wdt_add(TaskHandle_t task) {
  if (!g_wdt.timeoutS) return ESP_ERR_INVALID_STATE;
  if (!task) task = xTaskGetCurrentTaskHandle();
  if (g_wdt.last.count(task)) return ESP_ERR_INVALID_ARG;  // déjà surveillée, comme ESP-IDF : le délai court toujours
  g_wdt.last[task] = g_millis; return ESP_OK;
}
inline esp_err_t esp_task_wdt_delete(TaskHandle_t task) {
  wdtExpired(); return g_wdt.last.erase(task ? task : xTaskGetCurrentTaskHandle()) ? ESP_OK : ESP_ERR_INVALID_ARG;
}
inline esp_err_t esp_task_wdt_reset() {
  wdtExpired(); auto t = g_wdt.last.find(xTaskGetCurrentTaskHandle());
  if (t == g_wdt.last.end()) return ESP_ERR_NOT_FOUND;
  t->second = g_millis; return ESP_OK;
}
