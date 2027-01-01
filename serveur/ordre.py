#!/usr/bin/env python3
"""Lit l'état de l'alarme par le broker, ou lui donne un ordre signé (ADR-0008), sans passer par la page du mini PC.

  serveur/ordre.py <dossier de prepare.sh>            suit tout ce que dit l'ESP32, à son heure, jusqu'à Ctrl+C
  serveur/ordre.py <dossier de prepare.sh> ARM        arme
  serveur/ordre.py <dossier de prepare.sh> DISARM     désarme
  serveur/ordre.py <dossier de prepare.sh> "DELAYS 30 45"   30 s pour désarmer en rentrant, 45 s pour sortir

À lancer sur la machine du broker : le serveur n'a pas d'autre accès. Demande mosquitto_sub et mosquitto_rr, du paquet mosquitto-clients.
Un ordre demande la clé, dans le fichier cle-des-ordres, qui s'efface une fois collée dans les téléphones ; suivre l'alarme s'en passe.
"""
import hashlib
import hmac
import json
import re
import subprocess
import sys
import time
from pathlib import Path

SECONDS = 5  # au-delà, l'ESP32 ne répond pas


def when(line):
    """L'heure de ce que dit la ligne, et non celle où elle arrive : après une coupure, les deux diffèrent."""
    try:
        date = json.loads(line.split(" ", 1)[1])["t"]
    except (ValueError, KeyError, TypeError):  # présence, ordre, réponse : pas de date
        date = None
    return time.strftime("%H:%M:%S", time.localtime(date))


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    folder = Path(sys.argv[1])
    secrets = dict(line.split("=") for line in (folder / "serveur.secrets").read_text().split())
    port = re.search(r"^listener (\d+) 127\.0\.0\.1$", (folder / "mosquitto.conf").read_text(), re.M)[1]
    account = ["-h", "127.0.0.1", "-p", port, "-u", "serveur", "-P", secrets["mot_de_passe"]]
    if len(sys.argv) == 2:
        # Session gardée une heure : rien ne manque si le broker s'arrête un moment
        session = ["-V", "mqttv5", "-c", "-i", "ordre-suivi", "-x", "3600", "-q", "1"]
        lines = subprocess.Popen(["mosquitto_sub", *account, *session, "-t", "alarme/#", "-F", "%t %p"], stdout=subprocess.PIPE, text=True)
        for line in lines.stdout:
            print(when(line), line, end="", flush=True)
        return lines.wait()

    try:
        key = bytes.fromhex((folder / "cle-des-ordres").read_text())
    except FileNotFoundError:
        sys.exit("La cle des ordres n'est plus ici : elle est dans les telephones")
    # Le défi courant est dans le dernier état, que le broker garde ; s'il vient de changer, un second essai suffit
    result = None
    for _ in range(2):
        state = subprocess.run(["mosquitto_sub", *account, "-t", "alarme/state", "-C", "1", "-W", str(SECONDS)],
                               capture_output=True, text=True)
        if state.returncode:
            sys.exit(f"Pas d'etat de l'alarme : {state.stderr.strip() or 'ESP32 jamais connecte ?'}")
        text = f"{sys.argv[2]} {json.loads(state.stdout)['challenge']}"
        signature = hmac.new(key, text.encode(), hashlib.sha256).hexdigest()
        # mosquitto_rr écoute les réponses avant d'envoyer l'ordre, et rend la première
        reply = subprocess.run(["mosquitto_rr", *account, "-q", "1", "-t", "alarme/order", "-e", "alarme/reply", "-m", f"{text} {signature}", "-W", str(SECONDS)],
                               capture_output=True, text=True)
        answer = json.loads(reply.stdout) if reply.stdout else {}
        result = answer.get("result") if answer.get("signature") == signature else None
        if result != "STALE":
            break
    print({None: "Pas de reponse de l'ESP32", "OK": "Fait"}.get(result, f"Refuse : {result}"))
    return 0 if result == "OK" else 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        pass
