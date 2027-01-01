#!/bin/bash
# Tests des pages web (lib/HttpServer/page.h, serveur/alarme/pages) dans Chromium. Nécessite node et le module playwright
# (préinstallés dans les sessions cloud ; ailleurs : npm i playwright && npx playwright install chromium).
# connexion.js et alarme.js lancent le vrai serveur du mini PC : apt-get install openssl python3-paho-mqtt python3-waitress.
# Le dernier va du bouton de la page à l'ESP32 simulé, par un vrai broker : ce que demande ../mqtt/setup.sh en plus.
set -uo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); rc=0
node "$HERE/historique.js" || rc=1
node "$HERE/csrf.js" || rc=1
node "$HERE/sans-date.js" || rc=1
node "$HERE/delais.js" || rc=1
node "$HERE/redemarrages.js" || rc=1
node "$HERE/connexion-esp32.js" || rc=1
node "$HERE/connexion.js" || rc=1
node "$HERE/alarme.js" || rc=1
"$HERE/../mqtt/setup.sh" && python3 "$HERE/../mqtt/essai.py" page || rc=1
exit $rc
