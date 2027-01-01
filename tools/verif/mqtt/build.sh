#!/bin/bash
# Compile l'ESP32 simulé (esp32.cpp) : build.sh <MqttConfig.h> <sortie>. Lancer setup.sh avant
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); REPO=$(cd "$HERE/../../.." && pwd); V=${VERIF_DIR:-$HOME/.cache/alarme-verif}/mqtt
MOCK=$HERE/../host-b10/mock; IDF=$V/esp-idf/components; O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
TLS=$V/mbedtls/library
INC="-I $HERE/shim -I $V/mbedtls/include -I $V/esp-mqtt/include -I $V/esp-mqtt/lib/include -I $IDF/esp-tls -I $IDF/esp-tls/private_include \
  -I $IDF/esp-tls/esp-tls-crypto -I $IDF/tcp_transport/include -I $IDF/tcp_transport/private_include"
cat > "$O/MqttConfig.h" < "$1"
for f in "$V"/esp-mqtt/mqtt_client.c "$V"/esp-mqtt/lib/*.c "$IDF"/esp-tls/{esp_tls,esp_tls_mbedtls,esp_tls_error_capture}.c \
  "$IDF"/tcp_transport/{transport,transport_ssl,transport_internal}.c; do
  gcc -g -O1 -w -Werror=implicit-function-declaration -DESP_PLATFORM -D_GNU_SOURCE -include sdkconfig.h -include freertos/FreeRTOS.h $INC -c "$f" -o "$O/$(basename "$f").o" &
done
for f in "$HERE"/{esp32,shim/shim}.cpp "$REPO"/src/main.cpp "$REPO"/lib/{Alarm,EventQueue,LedAlertOutput,MqttLink,SDManager,ServerLink,TimeManager}/*.cpp; do
  g++ -g -O1 -std=gnu++17 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -include "$O/MqttConfig.h" $INC -I "$MOCK" -I "$REPO/lib/HttpServer" \
    $(for d in Alarm EventQueue LedAlertOutput MqttLink SDManager ServerLink TimeManager WiFiManager; do echo -n "-I $REPO/lib/$d "; done) \
    -c "$f" -o "$O/$(basename "$f").o" &
done
for j in $(jobs -p); do wait "$j"; done
g++ -o "$2" "$O"/*.o "$TLS"/libmbedtls.a "$TLS"/libmbedx509.a "$TLS"/libmbedcrypto.a -pthread
