#!/bin/bash
# Installe, sous Ubuntu ou Debian, ce que lance l'adaptateur C++ du socle : PlatformIO, Mosquitto, deux Caddy, les paquets du serveur,
# les sources d'ESP-IDF. Lancé par la CI avant le socle, et au démarrage d'une session cloud. Idempotent, une demi-minute la première fois.
# Seul Mosquitto vient de la distribution : la machine de la CI change de version d'Ubuntu sans prévenir, le reste a la sienne ici.
# Dossier : $VERIF_DIR (défaut ~/.cache/alarme-verif)
set -euo pipefail
cd "$(dirname "$0")/../../.."
# Un dépôt privé à copie publique n'y joue que ses contrôles, sans ces outils, et ses minutes sont comptées
if [ "${GITHUB_ACTIONS:-}" = true ] && grep -qs '^\[public_copy\]' .socle/policy.toml; then
  echo "Outils inutiles ici : les étapes tournent dans la copie publique"
  exit 0
fi
V=${VERIF_DIR:-$HOME/.cache/alarme-verif}; mkdir -p "$V"
if ! dpkg -s mosquitto mosquitto-clients > /dev/null 2>&1; then
  sudo apt-get update -qq
  sudo DEBIAN_FRONTEND=noninteractive apt-get install -y -qq mosquitto mosquitto-clients
fi
# Depuis la 26.04, AppArmor refuse à Mosquitto tout fichier hors de ses dossiers à lui : ceux des essais sont dans /tmp
if [ -f /etc/apparmor.d/mosquitto ] && aa-enabled -q 2> /dev/null && ! grep -qs alarme-mqtt /etc/apparmor.d/local/mosquitto; then
  echo '/tmp/alarme-mqtt-*/** rwk,' | sudo tee -a /etc/apparmor.d/local/mosquitto > /dev/null
  sudo apparmor_parser -r /etc/apparmor.d/mosquitto
fi
# PlatformIO à part, sans toucher au Python de la machine
[ -x "$V/pio/bin/pio" ] || { python3 -m venv "$V/pio"; "$V/pio/bin/pip" install -q --disable-pip-version-check platformio==6.2.0; }
paquets() { [ -f "$V/$1/.pret" ] || { "$V/pio/bin/pip" install -q --disable-pip-version-check --target "$V/$1" "${@:2}"; touch "$V/$1/.pret"; }; }
# paho-mqtt a changé d'interface entre ses versions 1 et 2 : le serveur marche avec celle d'Ubuntu 24.04 et celle de Debian 13
paquets serveur-ubuntu-24.04 paho-mqtt==1.6.1 waitress==2.1.2
paquets serveur-debian-13 paho-mqtt==2.1.0 waitress==3.0.2
# Le réglage qui protège les téléphones connectés n'a pas le même nom dans le Caddy d'Ubuntu 24.04 et dans un récent (ADR-0011)
caddy() {  # version, empreinte de son archive
  [ -x "$V/caddy-$1/caddy" ] && return
  mkdir -p "$V/caddy-$1"
  curl -sSfL -o "$V/caddy-$1/caddy.tgz" "https://github.com/caddyserver/caddy/releases/download/v$1/caddy_$1_linux_amd64.tar.gz"
  echo "$2  $V/caddy-$1/caddy.tgz" | sha512sum -c --quiet
  tar -xzf "$V/caddy-$1/caddy.tgz" -C "$V/caddy-$1" caddy
}
caddy 2.6.2 ae18c0facae7c8ee872492a1ba63a4c7608915d6d9fe267aef4f869cf65ebd4b7f9ff57f609aff2bd52db98c761d877b574aea2c0c9ddc2ec53d0d5e174cb542
caddy 2.10.2 747df7ee74de188485157a383633a1a963fd9233b71fbb4a69ddcbcc589ce4e2cc82dacf5dbbe136cb51d17e14c59daeb5d9bc92487610b0f3b93680b2646546
tools/verif/mqtt/setup.sh
echo "Outils prets dans $V"
