#!/bin/bash
# Banc hôte pour B10 : compile le vrai src/main.cpp et les librairies du projet, sauf le WiFi et le serveur web, avec
# un Arduino simulé (mock/) et joue les scénarios de redémarrage et de blocage. Nécessite g++.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); REPO=$(cd "$HERE/../../.." && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
build() { g++ -std=gnu++17 -Wall -Wextra -Wno-unused-parameter "$@" -I "$HERE/mock" -I "$HERE/mock-mqtt" -I "$REPO/lib/HttpServer" \
  -I "$REPO/lib/Alarm" -I "$REPO/lib/LedAlertOutput" -I "$REPO/lib/TimeManager" -I "$REPO/lib/WiFiManager" \
  -I "$REPO/lib/SDManager" -I "$REPO/lib/EventQueue" -I "$REPO/lib/ServerLink" -I "$REPO/lib/MqttLink" "$HERE/driver.cpp" "$REPO/src/main.cpp" \
  "$REPO"/lib/{Alarm,EventQueue,LedAlertOutput,MqttLink,SDManager,ServerLink,TimeManager}/*.cpp; }
# Le firmware normal avec la liaison (mock-mqtt/MqttConfig.h), celui d'essais sans elle : MQTT_HOST vide, comme sans MqttConfig.h
build -include "$HERE/mock-mqtt/MqttConfig.h" -o "$T/banc" & build -DALARME_DEBUG_HEAP -include "$HERE/mock-mqtt/MqttAbsent.h" -o "$T/essais" & wait -n; wait -n
rc=0
SCENARIOS=(premier-demarrage coupure-courant-arme crash-en-alerte reset-pendant-delai reset-logiciel-arme led-eteinte-apres-alerte led-clignote-en-alerte watchdog-tours-legitimes boucle-figee-armee carte-inseree-apres-demarrage reset-pendant-stabilisation \
  serveur-web-bloque carte-absente-bloque mouvement-pendant-setup serveur-web-fige-sans-fin arme-puis-fige detection-figee journal-ordre-et-dates \
  alerte-avant-l-heure redemarrage-avant-l-heure heure-jamais-connue redemarrages-et-leur-cause delai-de-sortie redemarrage-pendant-delai-de-sortie valeur-nvs-invalide)
LIAISON=(liaison-broker-absent liaison-broker-lent-puis-muet liaison-ordre-boucle-figee liaison-redemarrage)
for s in "${SCENARIOS[@]}" "${LIAISON[@]}"; do
  # Un scénario tient en bien moins d'une seconde ; borné, un code qui n'atteint jamais l'état attendu échoue
  timeout 10 "$T/banc" "$s" > "$T/out" || { echo "ECHEC scenario $s (code $?)"; rc=1; }
  grep "^Scenario\|^  " "$T/out"
done
# Le firmware de la séance d'essais (env:essais, docs/ESSAIS.md) : ses traces, et tout le reste comme l'autre
echo "Scenarios du firmware d'essais"
for s in traces-d-essai liaison-pas-reglee "${SCENARIOS[@]}"; do
  timeout 10 "$T/essais" "$s" > "$T/out" || { echo "ECHEC scenario $s, firmware d'essais (code $?)"; grep ECHEC "$T/out"; rc=1; }
  [ "$s" != traces-d-essai ] && [ "$s" != liaison-pas-reglee ] || grep "^  " "$T/out"
done
# Le vrai serveur web, sans réseau : ce que /state rend, ce que /arm et /disarm exigent, qui entre ; puis sans mot de passe simple
for v in "" -DSANS_MOT_DE_PASSE_SIMPLE; do
  echo "Scenario serveur $v"; : > "$T/out"
  { "$HERE/serveur.sh" "$T/serveur" $v && timeout 10 "$T/serveur" > "$T/out"; } || { echo "ECHEC serveur $v (code $?)"; rc=1; }
  grep "^  " "$T/out"
done
# Trois fils sur le module Alarm et ses files, sous ThreadSanitizer ; sans adresses aléatoires, qu'il ne supporte pas partout
echo "Scenario concurrence"
g++ -std=gnu++17 -Wall -Wextra -g -O1 -fsanitize=thread -I "$REPO/lib/Alarm" -I "$REPO/lib/EventQueue" -I "$REPO/lib/ServerLink" \
  "$HERE/concurrence.cpp" "$REPO"/lib/{Alarm,EventQueue,ServerLink}/*.cpp -o "$T/concurrence" -pthread
timeout 60 setarch "$(uname -m)" -R "$T/concurrence" 2> "$T/tsan" || { echo "ECHEC concurrence (code $?)"; head -20 "$T/tsan"; rc=1; }
[ $rc -eq 0 ] && echo "Tous les scenarios passent" || echo "ECHEC"
exit $rc
