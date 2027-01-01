// À la place du certificat que generate_cert.py fabrique au build : le banc n'a pas de TLS
#pragma once
#include <stdint.h>
static unsigned char CERT_DER[] = {0};
static uint16_t CERT_DER_LEN = 1;
static unsigned char KEY_DER[] = {0};
static uint16_t KEY_DER_LEN = 1;
