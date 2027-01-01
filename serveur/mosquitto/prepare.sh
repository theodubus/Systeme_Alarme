#!/bin/bash
# Prépare le broker de l'alarme : tire les secrets au hasard, écrit la configuration de Mosquitto dans un dossier, et le
# MqttConfig.h à mettre dans le firmware. Il ne démarre rien et ne touche pas à une installation existante.
#   serveur/mosquitto/prepare.sh <dossier à créer> <adresse du mini PC> [port] [port local]
set -euo pipefail
[ $# -ge 2 ] || { sed -n 2,4p "$0" | cut -c3-; exit 1; }
HERE=$(cd "$(dirname "$0")" && pwd); HOST=$2; PORT=${3:-8883}; LOCAL=${4:-18830}  # pas 1883, que prend le Mosquitto installé par un paquet
[ ! -e "$1" ] || { echo "$1 existe deja : ses secrets seraient perdus. Supprime-le d'abord, ou donne un autre dossier"; exit 1; }
for c in openssl mosquitto_passwd; do command -v $c > /dev/null || { echo "Il manque $c (paquets openssl et mosquitto)"; exit 1; }; done
# Debian le range hors du PATH d'un utilisateur ordinaire
MOSQUITTO=$(PATH="$PATH:/usr/sbin:/usr/local/sbin" command -v mosquitto) || { echo "Il manque mosquitto (paquet mosquitto)"; exit 1; }
umask 077; mkdir -p "$1/donnees"; D=$(cd "$1" && pwd)

openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -days 7300 -subj "/CN=alarme-broker" \
  -keyout "$D/broker.key" -out "$D/broker.crt" 2> /dev/null
ESP32=$(openssl rand -hex 16); SERVEUR=$(openssl rand -hex 16); KEY=$(openssl rand -hex 32)
printf 'alarme:%s\nserveur:%s\n' "$ESP32" "$SERVEUR" > "$D/passwd"; mosquitto_passwd -U "$D/passwd"
cp "$HERE/acl" "$D/acl"; chmod 600 "$D/acl"
sed "s|@DOSSIER@|$D|; s|@PORT@|$PORT|; s|@PORT_LOCAL@|$LOCAL|" "$HERE/alarme.conf" > "$D/mosquitto.conf"

{ echo '// Écrit par serveur/mosquitto/prepare.sh. Ne jamais le committer'
  echo "#define MQTT_HOST     \"$HOST\""
  echo "#define MQTT_PORT     $PORT"
  echo '#define MQTT_USER     "alarme"'
  echo "#define MQTT_PASSWORD \"$ESP32\""
  echo "#define MQTT_ORDER_KEY \"$KEY\""
  echo '#define MQTT_BROKER_CERT \'
  sed 's/.*/  "&\\n" \\/' "$D/broker.crt"; echo '  ""'; } > "$D/MqttConfig.h"
printf 'mot_de_passe=%s\n' "$SERVEUR" > "$D/serveur.secrets"
# Elle désarme l'alarme : ni le broker ni le serveur n'en ont besoin, et ils ne doivent pas l'avoir (ADR-0010)
echo "$KEY" > "$D/cle-des-ordres"
# Lancé par root, Mosquitto continue sous l'utilisateur `mosquitto`, qui doit lire ces fichiers-là, et eux seuls
if [ "$(id -u)" = 0 ] && id mosquitto > /dev/null 2>&1; then
  chown -R mosquitto "$D"/{donnees,passwd,acl,broker.key,broker.crt,mosquitto.conf}
  chown ":$(id -gn mosquitto)" "$D"; chmod 750 "$D"
fi

cat <<FIN
Pret, dans $D :
  mosquitto.conf    la configuration du broker
  MqttConfig.h      a copier dans lib/MqttLink/ avant de compiler le firmware ; il contient la cle des ordres
  serveur.secrets   le mot de passe du serveur
  cle-des-ordres    a coller une fois dans chaque telephone
La cle des ordres desarme l'alarme : une fois en place, efface d'ici MqttConfig.h et cle-des-ordres.
Pour demarrer le broker :
  $MOSQUITTO -c $D/mosquitto.conf
FIN
