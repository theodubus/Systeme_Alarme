#pragma once
// Les réglages du SDK d'arduino-esp32 2.0.17 (son sdkconfig) qui comptent ici ; sans les websockets, que l'alarme n'utilise pas
#define CONFIG_ESP_TLS_USING_MBEDTLS 1
#define CONFIG_MQTT_PROTOCOL_311 1
#define CONFIG_MQTT_TRANSPORT_SSL 1
#define CONFIG_MBEDTLS_SSL_ALPN 1
#define IDF_VER "v4.4.7"
// ESP-IDF amène ces en-têtes par les siens ; ici, ils passent en tête de chaque source (-include)
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/queue.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <netinet/tcp.h>
#include <stddef.h>
#include <unistd.h>
typedef struct in_addr ip_addr_t;
#define ipaddr_ntoa(a) inet_ntoa(*(a))
#define __containerof(ptr, type, member) ((type*)((char*)(ptr) - offsetof(type, member)))
#define STAILQ_FOREACH_SAFE(var, head, field, next) \
  for ((var) = STAILQ_FIRST(head); (var) && ((next) = STAILQ_NEXT(var, field), 1); (var) = (next))
