#!/usr/bin/env python3
"""L'ESP32 simulé, sur le mini PC où serveur/README.md a installé l'alarme (T-0024, ADR-0013) : de quoi essayer la page et le téléphone tant que le vrai n'est
pas branché. Le vrai firmware, avec ses délais, sans capteur ni sirène. À lancer par sudo :

  simule.py demarre      le compile, une à trois minutes, et le lance ; il continue une fois la session SSH fermée
  simule.py mouvement    son capteur voit quelqu'un pendant 3 s
  simule.py console      ce que le vrai écrirait sur la sienne, jusqu'à Ctrl+C
  simule.py retire       l'arrête et efface ce qu'il a laissé : programme, état gardé par le broker, événements de l'historique
"""
import contextlib
import os
import re
import shutil
import sqlite3
import stat
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
UNIT = "alarme-esp32-simule"
COMMANDS = Path(f"/run/{UNIT}/commandes")
BROKER, SERVER = Path("/var/lib/alarme-broker"), Path("/var/lib/alarme")
MARK = "face"  # le début de la série de ses événements, que shim/shim.cpp écrit : le vrai ESP32 tire la sienne au hasard

# Un utilisateur qui n'existe que le temps du service, sans aucun droit ; son /var/tmp, à lui seul, disparaît avec lui (ADR-0013). Il ne peut pas lire
# MqttConfig.h : start() le lui passe par le tube, qui sert ensuite aux commandes
SERVICE = ["systemd-run", "--quiet", "--collect", f"--unit={UNIT}", "-p", "DynamicUser=yes", "-p", "ProtectHome=yes", "-p", f"RuntimeDirectory={UNIT}",
           "-p", "RuntimeDirectoryMode=0700", "-E", "VERIF_DIR=/var/tmp/verif", "-E", "ALARME_NEUF=1", "/bin/sh", "-ec",
           f'umask 077; cd /var/tmp; mkfifo {COMMANDS}; cat {COMMANDS} > MqttConfig.h; {HERE}/setup.sh; {HERE}/build.sh MqttConfig.h esp32; exec ./esp32 <> {COMMANDS}']


def systemctl(*arguments):
    return subprocess.run(["systemctl", *arguments], capture_output=True, text=True)


def running():
    return systemctl("is-active", UNIT).stdout.strip() in ("active", "activating")


def said(since):
    """Ce que le service a écrit depuis cet instant."""
    return subprocess.run(["journalctl", "-u", UNIT, f"--since=@{int(since)}", "-o", "cat", "--no-pager"], capture_output=True, text=True).stdout


def linked(broker):
    """Un ESP32, vrai ou simulé, est-il relié au broker en ce moment ? Ce que garde le broker ne le dit pas : après une coupure de courant,
    il croit encore « online » un ESP32 simulé qui n'existe plus."""
    port = int(re.search(r"^listener (\d+)$", (broker / "mosquitto.conf").read_text(), re.M)[1])
    tables = [t for t in map(Path, ("/proc/net/tcp", "/proc/net/tcp6")) if t.is_file()]  # sans IPv6, la seconde n'existe pas
    connections = [line.split() for table in tables for line in table.read_text().splitlines()[1:]]
    return any(state == "01" and int(local.split(":")[1], 16) == port for _, local, _, state, *_ in connections)  # 01 : établie


def tell(path, text, flags=0):
    """Écrit au service par son tube. Le service le possède, root y écrit : ni lien ni fichier ordinaire, qui mèneraient root ailleurs."""
    pipe = os.open(path, os.O_WRONLY | os.O_NOFOLLOW | flags)
    try:
        if not stat.S_ISFIFO(os.fstat(pipe).st_mode):
            raise OSError(f"{path} n'est pas un tube")
        os.write(pipe, text.encode())
    finally:
        os.close(pipe)


def forget(database):
    """Retire de l'historique les événements de l'ESP32 simulé, et d'eux seuls ; rend leur nombre."""
    with contextlib.closing(sqlite3.connect(database, timeout=10)) as db, db:
        return db.execute("DELETE FROM event WHERE series LIKE ?", (MARK + "%",)).rowcount


def start():
    if running():
        sys.exit("Il tourne deja. Pour repartir de zero : retire, puis demarre")
    if linked(BROKER):
        sys.exit("Un ESP32 est deja relie au broker : les deux se chasseraient l'un l'autre. Debranche-le, et attends une demi-minute")
    if missing := [c for c in ("g++", "make") if not shutil.which(c)]:
        sys.exit(f"Il manque {' et '.join(missing)} : sudo apt install -y g++ make")
    if not (BROKER / "MqttConfig.h").is_file():
        sys.exit(f"{BROKER}/MqttConfig.h n'est pas la : c'est l'etape 2 du guide qui l'ecrit, et l'etape 8 qui l'efface. Remets ta copie a cet endroit")
    print("Compilation, une a trois minutes...", flush=True)
    since = time.time()
    try:
        if subprocess.run(SERVICE).returncode:
            sys.exit("systemd ne l'a pas lance")
        while running() and not COMMANDS.exists():
            time.sleep(0.1)
        if COMMANDS.exists():
            tell(COMMANDS, (BROKER / "MqttConfig.h").read_text())  # attend qu'il lise
        while "[Liaison] Connectee au serveur" not in (output := said(since)):
            if not running():
                sys.exit(f"{output[-2000:]}\nIl n'a pas demarre, et n'a rien laisse")
            if "[Liaison] Echec" in output:
                sys.exit(f"{output[-2000:]}\nIl tourne, mais ne joint pas le broker : sudo journalctl -u alarme-broker")
            time.sleep(0.5)
    except KeyboardInterrupt:  # le service, lui, continuerait
        systemctl("stop", UNIT)
        raise
    print("L'ESP32 simule est relie : la page le montre. Il dure jusqu'a « retire », ou au redemarrage du mini PC")


def motion():
    try:
        tell(COMMANDS, "pir 1\n", os.O_NONBLOCK)  # sans personne pour lire, une erreur au lieu d'attendre
        time.sleep(3)
        tell(COMMANDS, "pir 0\n", os.O_NONBLOCK)
    except OSError:
        sys.exit("Il ne tourne pas : demarre d'abord")
    print("Le capteur a vu quelqu'un. Armee, l'alarme le montre ; desarmee, ou pendant le delai de sortie, elle l'ignore")


def console():
    os.execvp("journalctl", ["journalctl", "-u", UNIT, "-o", "cat", "-n", "50", "-f"])


def remove():
    systemctl("stop", UNIT)
    end = time.monotonic() + 3  # le broker met un instant à voir la connexion se fermer
    while (real := linked(BROKER)) and time.monotonic() < end:
        time.sleep(0.3)
    # Encore relié, c'est le vrai : ce que garde le broker est à lui
    services = ["alarme"] if real else ["alarme", "alarme-broker"]
    systemctl("stop", *services)
    if not real:
        (BROKER / "donnees/mosquitto.db").unlink(missing_ok=True)
    database = SERVER / "alarme.sqlite"
    events = forget(database) if database.is_file() else 0
    if systemctl("start", *reversed(services)).returncode:
        sys.exit("Le serveur ne repart pas : sudo journalctl -u alarme -u alarme-broker")
    print(f"Retire : le programme, son utilisateur, et {events} evenement(s) de l'historique" +
          (". Ce que garde le broker reste : un vrai ESP32 y est relie" if real else ", et ce que gardait le broker"))


if __name__ == "__main__":
    actions = {"demarre": start, "mouvement": motion, "console": console, "retire": remove}
    if len(sys.argv) != 2 or sys.argv[1] not in actions:
        sys.exit(__doc__)
    if os.geteuid():
        sys.exit(f"A lancer par sudo : sudo {Path(__file__).resolve()} {sys.argv[1]}")
    try:
        actions[sys.argv[1]]()
    except KeyboardInterrupt:
        sys.exit(1)
