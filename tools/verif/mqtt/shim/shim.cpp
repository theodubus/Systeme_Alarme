// FreeRTOS et ESP-IDF, réduits à ce qu'il faut pour que le vrai firmware et le vrai client MQTT tournent sur un ordinateur
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <random>
#include <string>
#include <thread>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

typedef std::unique_lock<std::mutex> Lock;
static const auto start = std::chrono::steady_clock::now();
static std::chrono::milliseconds ms(TickType_t t) { return std::chrono::milliseconds(t); }

struct ShimTask { TaskFunction_t fn; void* arg; };
struct ShimMutex { std::recursive_mutex m; };
struct ShimEvents { std::mutex m; std::condition_variable cv; EventBits_t bits = 0; };
struct ShimQueue { std::mutex m; std::condition_variable cv; size_t length, itemSize; std::deque<std::string> items; };
struct ShimEventLoop { esp_event_handler_t handler = nullptr; void* arg = nullptr; };
static thread_local ShimTask* current = nullptr;

extern "C" {
void shimLog(const char* tag, const char* format, ...) {
  static const bool on = getenv("ESP_LOG");
  if (!on) return;
  char line[300]; va_list a; va_start(a, format); vsnprintf(line, sizeof line, format, a); va_end(a);
  fprintf(stderr, "%8lld %s: %s\n", (long long)(esp_timer_get_time() / 1000), tag, line);
}
int64_t esp_timer_get_time(void) { return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count(); }
void esp_fill_random(void* out, size_t size) { static std::random_device d; static std::mutex m; Lock l(m); for (size_t i = 0; i < size; i++) static_cast<uint8_t*>(out)[i] = d(); }
// Le firmware en tire la série de ses événements : son début dit à simule.py lesquels sont d'un ESP32 simulé
uint32_t esp_random(void) { uint16_t x; esp_fill_random(&x, sizeof x); return 0xface0000u | x; }
esp_err_t esp_read_mac(uint8_t* mac, esp_mac_type_t) { memset(mac, 0, 6); return ESP_OK; }
// Sans autre cause (esp32.cpp, `redemarre`) : redémarrage logiciel, capteur déjà stabilisé
esp_reset_reason_t esp_reset_reason(void) { const char* why = getenv("ALARME_CAUSE"); return why ? (esp_reset_reason_t)atoi(why) : ESP_RST_SW; }

static TaskHandle_t startTask(TaskFunction_t fn, void* arg) {
  ShimTask* t = new ShimTask{fn, arg};
  std::thread([t] { current = t; t->fn(t->arg); }).detach();
  return t;
}
TaskHandle_t xTaskCreateStaticPinnedToCore(TaskFunction_t fn, const char*, uint32_t, void* arg, UBaseType_t, StackType_t*, StaticTask_t*, BaseType_t) { return startTask(fn, arg); }
BaseType_t xTaskCreate(TaskFunction_t fn, const char*, uint32_t, void* arg, UBaseType_t, TaskHandle_t* out) { TaskHandle_t t = startTask(fn, arg); if (out) *out = t; return pdTRUE; }
void vTaskDelete(TaskHandle_t) { pthread_exit(nullptr); }
TaskHandle_t xTaskGetCurrentTaskHandle(void) { static ShimTask loop; return current ? current : &loop; }
TickType_t xTaskGetTickCount(void) { return esp_timer_get_time() / 1000; }
void vTaskDelay(TickType_t t) { std::this_thread::sleep_for(ms(t)); }
void vTaskDelayUntil(TickType_t* last, TickType_t t) { *last += t; std::this_thread::sleep_until(start + ms(*last)); }
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t) { return 4000; }

SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void) { return new ShimMutex; }
BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t m, TickType_t) { m->m.lock(); return pdTRUE; }
BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t m) { m->m.unlock(); return pdTRUE; }
void vSemaphoreDelete(SemaphoreHandle_t m) { delete m; }

EventGroupHandle_t xEventGroupCreate(void) { return new ShimEvents; }
EventBits_t xEventGroupSetBits(EventGroupHandle_t g, EventBits_t bits) { Lock l(g->m); g->bits |= bits; g->cv.notify_all(); return g->bits; }
EventBits_t xEventGroupClearBits(EventGroupHandle_t g, EventBits_t bits) { Lock l(g->m); EventBits_t was = g->bits; g->bits &= ~bits; return was; }
EventBits_t xEventGroupGetBits(EventGroupHandle_t g) { Lock l(g->m); return g->bits; }
EventBits_t xEventGroupWaitBits(EventGroupHandle_t g, EventBits_t bits, BaseType_t clear, BaseType_t all, TickType_t ticks) {
  Lock l(g->m);
  auto ready = [&] { return all ? (g->bits & bits) == bits : (g->bits & bits) != 0; };
  if (ticks == portMAX_DELAY) g->cv.wait(l, ready); else g->cv.wait_for(l, ms(ticks), ready);
  EventBits_t was = g->bits; if (clear && ready()) g->bits &= ~bits; return was;
}
void vEventGroupDelete(EventGroupHandle_t g) { delete g; }

QueueHandle_t xQueueCreate(UBaseType_t length, UBaseType_t itemSize) { ShimQueue* q = new ShimQueue; q->length = length; q->itemSize = itemSize; return q; }
BaseType_t xQueueSend(QueueHandle_t q, const void* item, TickType_t) {
  Lock l(q->m); if (q->items.size() >= q->length) return pdFALSE;
  q->items.emplace_back(static_cast<const char*>(item), q->itemSize); q->cv.notify_one(); return pdTRUE;
}
BaseType_t xQueueReceive(QueueHandle_t q, void* out, TickType_t ticks) {
  Lock l(q->m); if (!q->cv.wait_for(l, ms(ticks), [&] { return !q->items.empty(); })) return pdFALSE;
  memcpy(out, q->items.front().data(), q->itemSize); q->items.pop_front(); return pdTRUE;
}

esp_err_t esp_event_loop_create(const esp_event_loop_args_t*, esp_event_loop_handle_t* loop) { *loop = new ShimEventLoop; return ESP_OK; }
esp_err_t esp_event_loop_delete(esp_event_loop_handle_t loop) { delete loop; return ESP_OK; }
esp_err_t esp_event_loop_run(esp_event_loop_handle_t, TickType_t) { return ESP_OK; }
// Le client poste puis fait tourner sa boucle aussitôt, dans la même tâche : livré tout de suite, l'ordre est le même
esp_err_t esp_event_post_to(esp_event_loop_handle_t loop, esp_event_base_t base, int32_t id, void* data, size_t, TickType_t) {
  if (loop->handler) loop->handler(loop->arg, base, id, data);
  return ESP_OK;
}
esp_err_t esp_event_handler_register_with(esp_event_loop_handle_t loop, esp_event_base_t, int32_t, esp_event_handler_t handler, void* arg) { loop->handler = handler; loop->arg = arg; return ESP_OK; }
}
