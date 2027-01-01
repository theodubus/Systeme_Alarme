#!/bin/bash
# Ubuntu, depuis la 26.04, enferme Mosquitto par AppArmor dans ses dossiers à lui : sans cette règle, le broker de l'alarme n'y lit pas ses propres
# fichiers, et ne démarre jamais. À lancer par root ; là où le système n'a pas ce profil, ne change rien.
#   serveur/mosquitto/apparmor.sh ouvre     lui laisse lire /var/lib/alarme-broker, et n'y écrire que donnees/ ; se relance sans risque
#   serveur/mosquitto/apparmor.sh ferme     retire cette règle
# Un autre dossier que /etc/apparmor.d se donne en dernier, pour les tests.
set -euo pipefail
case "${1:-}" in ouvre | ferme) ;; *) sed -n 2,6p "$0" | cut -c3-; exit 1 ;; esac
PROFILES=${2:-/etc/apparmor.d}; RULES=$PROFILES/local/mosquitto  # lu par le profil du système, qui le réserve aux règles d'ici
[ -f "$PROFILES/mosquitto" ] || { echo "Mosquitto n'est pas enferme par AppArmor ici : rien a changer"; exit 0; }

# Nos lignes seules portent cette marque : celles d'un autre usage de Mosquitto restent
if [ -f "$RULES" ]; then
  sed -i '/# alarme$/d' "$RULES"
  [ -s "$RULES" ] || rm "$RULES"
fi
if [ "$1" = ouvre ]; then
  mkdir -p "$PROFILES/local"
  if [ -n "$(tail -c1 "$RULES" 2> /dev/null)" ]; then echo >> "$RULES"; fi  # une dernière ligne sans fin avalerait la nôtre
  printf '%s  # alarme\n' '/var/lib/alarme-broker/** r,' '/var/lib/alarme-broker/donnees/** rwk,' >> "$RULES"
fi
# Le profil se recharge sans arrêter Mosquitto. Noyau sans AppArmor : la règle attend qu'il en ait un. -T -W : le système garde le profil compilé d'un
# démarrage à l'autre, et ne voit pas qu'un fichier de règles a disparu ; sans refaire cette copie, la règle retirée resterait appliquée
if aa-enabled -q 2> /dev/null; then apparmor_parser -r -T -W "$PROFILES/mosquitto"; fi
if [ "$1" = ouvre ]; then echo "AppArmor laisse Mosquitto lire /var/lib/alarme-broker"; else echo "AppArmor : regle de l'alarme retiree"; fi
