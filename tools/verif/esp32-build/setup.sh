#!/bin/bash
# Télécharge une fois (~350 Mo, depuis GitHub) la chaîne de compilation ESP32, le cœur
# arduino-esp32 2.0.17, SdFat et fhessel/esp32_https_server (patchée comme patch_https_server.py).
# Dossier : $VERIF_DIR (défaut ~/.cache/alarme-verif). Idempotent.
set -euo pipefail
V=${VERIF_DIR:-$HOME/.cache/alarme-verif}; mkdir -p "$V"; cd "$V"
if [ ! -x xtensa-esp32-elf/bin/xtensa-esp32-elf-g++ ]; then
  curl -sSfL https://github.com/espressif/crosstool-NG/releases/download/esp-2021r2-patch5/xtensa-esp32-elf-gcc8_4_0-esp-2021r2-patch5-linux-amd64.tar.gz | tar xz
fi
if [ ! -f esp32-2.0.17/platform.txt ]; then
  curl -sSfL -o core.zip https://github.com/espressif/arduino-esp32/releases/download/2.0.17/esp32-2.0.17.zip
  unzip -q core.zip 'esp32-2.0.17/cores/*' 'esp32-2.0.17/variants/esp32/*' 'esp32-2.0.17/libraries/*' \
    'esp32-2.0.17/tools/sdk/esp32/*' 'esp32-2.0.17/platform.txt' 'esp32-2.0.17/boards.txt'
  rm core.zip
fi
[ -d sdfat ] || git clone -q --depth 1 --branch 2.2.3 https://github.com/greiman/SdFat.git sdfat
if [ ! -d fhessel ]; then
  git clone -q --depth 1 https://github.com/fhessel/esp32_https_server.git fhessel-src
  cp -r fhessel-src/src fhessel && rm -rf fhessel-src
  sed -i 's#<hwcrypto/sha.h>#<sha/sha_parallel_engine.h>#' fhessel/HTTPConnection.hpp
fi
echo "Pret : $V"
