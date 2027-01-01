#pragma once
// Ce que le firmware et le client MQTT emploient de FreeRTOS, sur des fils POSIX (shim.cpp). Les priorités ne comptent pas
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef uint32_t TickType_t; typedef unsigned int UBaseType_t; typedef int BaseType_t; typedef uint8_t StackType_t;
typedef struct ShimTask* TaskHandle_t; typedef void (*TaskFunction_t)(void*);
typedef struct { int unused; } StaticTask_t;
typedef struct ShimMutex* SemaphoreHandle_t; typedef struct ShimEvents* EventGroupHandle_t; typedef struct ShimQueue* QueueHandle_t;
typedef uint32_t EventBits_t;
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define portMAX_DELAY 0xffffffffu
#define portTICK_PERIOD_MS 1
#define pdMS_TO_TICKS(ms) (ms)
#define ARDUINO_RUNNING_CORE 1
TaskHandle_t xTaskCreateStaticPinnedToCore(TaskFunction_t fn, const char* name, uint32_t stackBytes, void* arg,
                                           UBaseType_t priority, StackType_t* stack, StaticTask_t* buffer, BaseType_t core);
BaseType_t xTaskCreate(TaskFunction_t fn, const char* name, uint32_t stackBytes, void* arg, UBaseType_t priority, TaskHandle_t* out);
void vTaskDelete(TaskHandle_t task);  // la sienne seulement
TaskHandle_t xTaskGetCurrentTaskHandle(void);
TickType_t xTaskGetTickCount(void);
void vTaskDelay(TickType_t ticks);
void vTaskDelayUntil(TickType_t* last, TickType_t ticks);
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t task);
SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void);
BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t m, TickType_t ticks);  // attend toujours sans fin
BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t m);
void vSemaphoreDelete(SemaphoreHandle_t m);
EventGroupHandle_t xEventGroupCreate(void);
EventBits_t xEventGroupSetBits(EventGroupHandle_t g, EventBits_t bits);
EventBits_t xEventGroupClearBits(EventGroupHandle_t g, EventBits_t bits);
EventBits_t xEventGroupGetBits(EventGroupHandle_t g);
EventBits_t xEventGroupWaitBits(EventGroupHandle_t g, EventBits_t bits, BaseType_t clear, BaseType_t all, TickType_t ticks);
void vEventGroupDelete(EventGroupHandle_t g);
QueueHandle_t xQueueCreate(UBaseType_t length, UBaseType_t itemSize);
BaseType_t xQueueSend(QueueHandle_t q, const void* item, TickType_t ticks);  // n'attend jamais
BaseType_t xQueueReceive(QueueHandle_t q, void* out, TickType_t ticks);
#ifdef __cplusplus
}
#endif
