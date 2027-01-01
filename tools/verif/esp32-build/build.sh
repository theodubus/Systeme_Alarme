#!/bin/bash
# Compile et lie le firmware hors PlatformIO (vérification seulement : aucun binaire à flasher).
# Usage : build.sh [racine_du_depot]   (lancer setup.sh avant)
# EXEMPLES_SEULEMENT=1 : ignore WiFiConfig.h / HttpConfig.h / MqttConfig.h locaux et utilise les modèles .example
# SANS_LIAISON=1 : sans MqttConfig.h, comme un firmware que le serveur ne concerne pas
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "${1:-$HERE/../../..}" && pwd)
V=${VERIF_DIR:-$HOME/.cache/alarme-verif}
CORE=$V/esp32-2.0.17; BIN=$V/xtensa-esp32-elf/bin; FH=$V/fhessel
[ -f "$CORE/platform.txt" ] || { echo "Lancer d'abord $HERE/setup.sh"; exit 1; }
CXX=$BIN/xtensa-esp32-elf-g++; CC=$BIN/xtensa-esp32-elf-gcc
RSP=$V/rsp; mkdir -p "$RSP"
for k in cpp c S link libs; do python3 "$HERE/flags.py" "$V" $k > "$RSP/$k.rsp"; done
sed '/^-w$/d' "$RSP/cpp.rsp" > "$RSP/cppw.rsp"    # avertissements visibles pour le code du projet
EXTRA="${VERIF_FLAGS:-} -DHTTPS_LOGLEVEL=1 -DHTTPS_CONNECTION_TIMEOUT=10000 -Wno-cpp"   # = build_flags de platformio.ini
LIBINC="-I$CORE/cores/esp32 -I$CORE/variants/esp32 -I$CORE/libraries/WiFi/src -I$CORE/libraries/SPI/src \
-I$CORE/libraries/FS/src -I$CORE/libraries/Preferences/src -I$V/sdfat/src -I$FH"

# Cœur Arduino et librairies : compilés une seule fois (cache)
C=$V/cache
if [ ! -f "$C/done" ]; then
  echo "Compilation du coeur Arduino et des librairies (une seule fois)..."
  mkdir -p "$C"; : > "$C/cmds"
  obj() { echo "$C/$(echo "$1" | md5sum | cut -c1-8)_$(basename "$1").o"; }
  for f in $CORE/cores/esp32/*.c $CORE/cores/esp32/libb64/*.c $(find $V/sdfat/src -name '*.c'); do
    echo "$CC @$RSP/c.rsp $LIBINC -c $f -o $(obj $f)" >> "$C/cmds"; done
  for f in $CORE/cores/esp32/*.cpp $CORE/libraries/{WiFi,SPI,FS,Preferences}/src/*.cpp $(find $V/sdfat/src -name '*.cpp') $FH/*.cpp; do
    echo "$CXX @$RSP/cpp.rsp $EXTRA $LIBINC -c $f -o $(obj $f)" >> "$C/cmds"; done
  for f in $CORE/cores/esp32/*.S; do [ -f "$f" ] && echo "$CC @$RSP/S.rsp $LIBINC -c $f -o $(obj $f)" >> "$C/cmds"; done
  xargs -P "$(nproc)" -I{} sh -c '{}' < "$C/cmds" 2> "$C/err.log" || { tail -30 "$C/err.log"; exit 1; }
  touch "$C/done"
fi

# Copie du projet (les fichiers gitignorés absents sont remplacés par les modèles .example)
W=$V/work; O=$V/out; rm -rf "$W" "$O"; mkdir -p "$W" "$O"
(cd "$REPO" && tar --exclude=.git --exclude=.pio -cf - .) | tar xf - -C "$W"
if [ -n "${EXEMPLES_SEULEMENT:-}" ]; then rm -f "$W"/lib/{HttpServer/HttpConfig.h,WiFiServer/WiFiConfig.h,MqttLink/MqttConfig.h}; fi
[ -f "$W/lib/HttpServer/HttpConfig.h" ] || cp "$W/lib/HttpServer/HttpConfig.h.example" "$W/lib/HttpServer/HttpConfig.h"
[ -f "$W/lib/WiFiServer/WiFiConfig.h" ] || cp "$W/lib/WiFiServer/WiFiConfig.h.example" "$W/lib/WiFiServer/WiFiConfig.h"
[ -f "$W/lib/MqttLink/MqttConfig.h" ] || cp "$W/lib/MqttLink/MqttConfig.h.example" "$W/lib/MqttLink/MqttConfig.h"
python3 "$W/generate_cert.py"
if [ -n "${SANS_LIAISON:-}" ]; then rm "$W/lib/MqttLink/MqttConfig.h"; fi
PINC="-I$W/include $(for d in "$W"/lib/*/; do echo -n "-I$d "; done)"
for f in "$W"/src/*.cpp "$W"/lib/*/*.cpp; do
  $CXX @"$RSP/cppw.rsp" $EXTRA -Wall -Wextra -Wno-unused-parameter $PINC $LIBINC -c "$f" -o "$O/$(basename "$f").o" 2>> "$O/diag.log" \
    || { grep -E "error|^$W/" "$O/diag.log" | sed "s|$W/||g" | head -40; exit 1; }
done
echo "Avertissements du projet :"; grep "^$W/.*warning:" "$O/diag.log" | sed "s|$W/||" | sort -u || echo "  aucun"
$CXX -o "$O/fw.elf" -Wl,--Map="$O/fw.map" @"$RSP/link.rsp" -Wl,--start-group "$O"/*.o "$C"/*.o @"$RSP/libs.rsp" -Wl,--end-group -Wl,-EL 2> "$O/link.log" \
  || { tail -30 "$O/link.log"; exit 1; }
$BIN/xtensa-esp32-elf-size -A "$O/fw.elf" | awk '/^\.(iram0\.text|iram0\.vectors|dram0\.data|flash\.text|flash\.rodata|flash\.appdesc)/{s+=$2} /^\.(dram0\.data|dram0\.bss)/{d+=$2} END{printf "Edition de liens OK. Flash ~%d o (%.1f%% de la partition app de 1310720 o) | RAM statique ~%d o\n", s, s*100/1310720, d}'
