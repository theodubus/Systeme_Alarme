#pragma once
// File FreeRTOS simulée : qui attend la relit toutes les 10 ms
#include <cstring>
#include <deque>
#include <string>
#include "FreeRTOS.h"
struct SimQueue { size_t length, itemSize; std::deque<std::string> items; };
typedef SimQueue* QueueHandle_t;
inline QueueHandle_t xQueueCreate(UBaseType_t length, UBaseType_t itemSize) { return new SimQueue{length, itemSize, {}}; }
inline BaseType_t xQueueSend(QueueHandle_t q, const void* item, TickType_t) {
  if (q->items.size() >= q->length) return pdFALSE;
  q->items.emplace_back(static_cast<const char*>(item), q->itemSize); return pdTRUE;
}
inline BaseType_t xQueueReceive(QueueHandle_t q, void* out, TickType_t ticks) {
  for (TickType_t t = 0; q->items.empty() && t < ticks; t += 10) simWait(10);
  if (q->items.empty()) return pdFALSE;
  memcpy(out, q->items.front().data(), q->itemSize); q->items.pop_front(); return pdTRUE;
}
