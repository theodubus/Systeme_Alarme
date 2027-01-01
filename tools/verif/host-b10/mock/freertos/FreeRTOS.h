#pragma once
// FreeRTOS simulé : loop() est le programme du banc, chaque tâche créée une coroutine (driver.cpp). L'horloge
// n'avance que par simWait() ; pendant qu'une tâche attend ou bloque, les autres tournent à leurs échéances, comme une
// tâche plus prioritaire interrompt loop() sur l'ESP32. Une milliseconde par tick, comme arduino-esp32
#include <cstdint>
typedef uint32_t TickType_t; typedef unsigned int UBaseType_t; typedef int BaseType_t; typedef uint8_t StackType_t;
typedef struct SimTask* TaskHandle_t; typedef void (*TaskFunction_t)(void*);
struct StaticTask_t {};
#define pdTRUE 1
#define pdFALSE 0
#define pdMS_TO_TICKS(ms) (ms)
#define ARDUINO_RUNNING_CORE 1
extern unsigned long g_millis;
void simWait(unsigned long ms);  // la tâche courante attend ou reste bloquée ms ; les autres tournent
TaskHandle_t xTaskGetCurrentTaskHandle();
