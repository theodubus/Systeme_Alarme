#pragma once
// Fausse signature, qui dépend de chaque octet de la clé et du texte : le banc signe avec la même. La vraie, contre un autre
// programme : tools/verif/mqtt/
#include <cstddef>
#include <cstdint>
#define MBEDTLS_MD_SHA256 6
struct mbedtls_md_info_t {};
inline const mbedtls_md_info_t* mbedtls_md_info_from_type(int) { static mbedtls_md_info_t info; return &info; }
inline int mbedtls_md_hmac(const mbedtls_md_info_t*, const uint8_t* key, size_t keySize, const uint8_t* data, size_t size, uint8_t* mac) {
  uint32_t h = 2166136261u;
  for (int i = 0; i < 32; i++) {
    for (size_t k = 0; k < keySize; k++) h = (h ^ key[k]) * 16777619u;
    for (size_t k = 0; k < size; k++) h = (h ^ data[k]) * 16777619u;
    mac[i] = h >> 24;
  }
  return 0;
}
