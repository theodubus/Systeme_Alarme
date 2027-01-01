#pragma once
// Traces d'ESP-IDF, coupées dans le firmware (CORE_DEBUG_LEVEL=0) ; ici, sur la sortie d'erreur si ESP_LOG est défini
#include <stdarg.h>
#ifdef __cplusplus
extern "C"
#endif
void shimLog(const char* tag, const char* format, ...);
#define ESP_LOGE(tag, ...) shimLog(tag, __VA_ARGS__)
#define ESP_LOGW(tag, ...) shimLog(tag, __VA_ARGS__)
#define ESP_LOGI(tag, ...) shimLog(tag, __VA_ARGS__)
#define ESP_LOGD(tag, ...) shimLog(tag, __VA_ARGS__)
#define ESP_LOGV(tag, ...) shimLog(tag, __VA_ARGS__)
