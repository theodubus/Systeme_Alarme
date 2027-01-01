#!/bin/bash
# Télécharge une fois, depuis GitHub, les sources du client MQTT et du TLS d'ESP-IDF, aux versions du SDK
# d'arduino-esp32 2.0.17 : ESP-IDF 4.4.7 (esp-tls, tcp_transport) et esp-mqtt bb9c8af, son sous-module. Et mbedtls 2.28,
# la série d'ESP-IDF 4.4, compilé ici : les distributions récentes n'ont plus que la 3, que ces sources ne connaissent pas.
# Dossier : $VERIF_DIR (défaut ~/.cache/alarme-verif). Idempotent. À installer à côté : apt-get install mosquitto mosquitto-clients
set -euo pipefail
for c in mosquitto mosquitto_sub mosquitto_pub mosquitto_passwd openssl g++ make; do
  command -v $c > /dev/null || { echo "Il manque $c : apt-get install mosquitto mosquitto-clients openssl g++ make"; exit 1; }
done
V=${VERIF_DIR:-$HOME/.cache/alarme-verif}/mqtt; mkdir -p "$V"; cd "$V"
fetch() {  # dossier, dépôt, référence, chemins
  [ -f "$1/.pret" ] && return
  rm -rf "$1"; git init -q "$1"
  git -C "$1" config advice.detachedHead false
  git -C "$1" sparse-checkout set --no-cone "${@:4}"
  git -C "$1" fetch -q --depth 1 --filter=blob:none "$2" "$3"
  git -C "$1" remote add origin "$2"; git -C "$1" config remote.origin.promisor true; git -C "$1" config remote.origin.partialclonefilter blob:none
  git -C "$1" checkout -q FETCH_HEAD; touch "$1/.pret"
}
fetch esp-idf https://github.com/espressif/esp-idf refs/tags/v4.4.7 /components/esp-tls /components/tcp_transport
fetch esp-mqtt https://github.com/espressif/esp-mqtt bb9c8af9d552b608dd3aabf9617bde757a538ebe '/*'
fetch mbedtls https://github.com/Mbed-TLS/mbedtls refs/tags/v2.28.8 '/*'
if [ ! -f mbedtls/.compile ]; then
  # Sûr entre plusieurs fils, comme le paquet de Debian et d'Ubuntu
  for option in MBEDTLS_THREADING_C MBEDTLS_THREADING_PTHREAD; do python3 mbedtls/scripts/config.py set $option; done
  make -s -C mbedtls/library -j"$(nproc)" CFLAGS="-O1 -w" static > mbedtls/compilation.log 2>&1 || { tail -20 mbedtls/compilation.log; exit 1; }
  touch mbedtls/.compile
fi
