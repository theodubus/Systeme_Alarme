#pragma once
// Pour les adresses mqtts://…, que l'alarme n'utilise pas : elle donne l'hôte et le port
#include <stdint.h>
#include <sys/types.h>
struct http_parser_url { uint16_t field_set, port; struct { uint16_t off, len; } field_data[7]; };
enum { UF_SCHEMA, UF_HOST, UF_PORT, UF_PATH, UF_QUERY, UF_FRAGMENT, UF_USERINFO };
static inline void http_parser_url_init(struct http_parser_url* u) { (void)u; }
static inline int http_parser_parse_url(const char* b, size_t n, int c, struct http_parser_url* u) { (void)b; (void)n; (void)c; (void)u; return 1; }
