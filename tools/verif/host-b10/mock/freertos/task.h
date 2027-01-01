#pragma once
#include "FreeRTOS.h"
TaskHandle_t xTaskCreateStaticPinnedToCore(TaskFunction_t fn, const char* name, uint32_t stackBytes, void* arg,
                                           UBaseType_t priority, StackType_t* stack, StaticTask_t* buffer, BaseType_t core);
inline UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t) { return 4000; }  // la pile n'est pas simulée
inline TickType_t xTaskGetTickCount() { return g_millis; }
inline void vTaskDelayUntil(TickType_t* last, TickType_t ticks) {
  *last += ticks;
  if (*last > g_millis) simWait(*last - g_millis);
}
inline void vTaskDelay(TickType_t ticks) { simWait(ticks); }
