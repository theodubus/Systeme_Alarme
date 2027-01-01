#!/usr/bin/env python3
"""La liaison avec le serveur contre un vrai broker (T-0019, ADR-0008) : l'ESP32 simulé (esp32.cpp : vrai firmware, vrai client
MQTT, vrai TLS), un Mosquitto réglé par serveur/mosquitto/prepare.sh, et un serveur joué par ce script. Les essais `programme…`
y mettent le vrai serveur, serveur/alarme (T-0021, T-0023, ADR-0010), interrogé comme par un téléphone.

Chaque essai a son broker, son ESP32 et ses ports ; ils tournent ensemble, environ une minute. Sort en code 1 au moindre échec.
  essai.py [nom d'un essai…]
  essai.py mini_pc            le broker installé par le guide, sous le systemd et l'AppArmor de cette machine : en CI seulement, il y touche au système
  essai.py page               du bouton de la vraie page, dans Chromium, à l'ESP32 : à demander, il lui faut node et Playwright
"""
import hashlib
import hmac
import http.client
import json
import os
import random
import re
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse
from pathlib import Path

HERE = Path(__file__).resolve().parent
PREPARE = HERE.parents[2] / "serveur/mosquitto/prepare.sh"
TMP = Path(tempfile.mkdtemp(prefix="alarme-mqtt-"))
REFERENCE = TMP / "reference"
OUTPUT = threading.Lock()
STARTED = []  # chacun dans son groupe, arrêté à la fin avec ce qu'il a lui-même lancé


# Sous les ports que le système prête aux connexions sortantes : l'une d'elles prendrait celui qu'un serveur n'a pas encore ouvert
PORTS = iter(random.sample(range(20000, 32000), 2000))


def free_port():
    """Un port libre, jamais rendu deux fois."""
    while True:
        port = next(PORTS)
        with socket.socket() as s:
            try:
                s.bind(("127.0.0.1", port))
                return port
            except OSError:
                pass


def wait(condition, seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if condition():
            return True
        time.sleep(0.02)
    return bool(condition())


class Lines:
    """Les lignes d'un programme, avec leur instant d'arrivée."""

    def __init__(self, command, **options):
        self.process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1,
                                        start_new_session=True, **options)
        STARTED.append(self.process.pid)
        self.lines = []
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        for line in self.process.stdout:
            self.lines.append((time.monotonic(), line.rstrip("\n")))

    def find(self, text, after=0.0):
        return next((t for t, line in list(self.lines) if t >= after and text in line), None)

    def stop(self, how=signal.SIGKILL):
        self.process.send_signal(how)
        self.process.wait()


class Broker:
    """Un Mosquitto préparé comme chez l'humain, avec les secrets compilés dans l'ESP32 simulé, sauf `stranger`."""

    def __init__(self, stranger=False):
        self.folder = TMP / f"broker{free_port()}"
        self.port, self.local = free_port(), free_port()
        subprocess.run([PREPARE, self.folder, "127.0.0.1", str(self.port), str(self.local)], check=True, stdout=subprocess.DEVNULL)
        if not stranger:
            for name in ("passwd", "broker.key", "broker.crt", "MqttConfig.h", "serveur.secrets", "cle-des-ordres"):
                shutil.copy(REFERENCE / name, self.folder / name)
        if os.getuid() == 0:  # sinon, il devient l'utilisateur mosquitto, qui n'a pas accès au dossier temporaire
            with (self.folder / "mosquitto.conf").open("a") as conf:
                conf.write("user root\n")
        self.start()

    def start(self):
        self.run = Lines(["mosquitto", "-v", "-c", str(self.folder / "mosquitto.conf")])
        if not wait(lambda: self.run.find("running"), 5):
            raise RuntimeError(f"Mosquitto ne demarre pas : {self.run.lines}")

    def secrets(self):
        return dict(line.split("=") for line in (self.folder / "serveur.secrets").read_text().split())


class Server:
    """Le serveur : lit tout ce que dit l'ESP32, signe des ordres."""

    def __init__(self, broker, options=()):
        self.broker, secrets = broker, broker.secrets()
        self.key = bytes.fromhex((broker.folder / "cle-des-ordres").read_text())
        self.account = ["-h", "127.0.0.1", "-p", str(broker.local), "-u", "serveur", "-P", secrets["mot_de_passe"]]
        self.options, self.received = list(options), []
        self.listen()

    def listen(self):
        self.sub = Lines(["mosquitto_sub", *self.account, "-q", "1", "-F", "%t %r %p", "-t", "alarme/#", *self.options])
        self.received.append(self.sub)

    def messages(self, topic, after=0.0):
        found = []
        for sub in self.received:
            for t, line in list(sub.lines):
                parts = line.split(" ", 2)
                if len(parts) == 3 and parts[0] == f"alarme/{topic}" and t >= after:
                    found.append((t, parts[2]))
        return found

    def state(self):
        states = self.messages("state")
        return json.loads(states[-1][1]) if states else {}

    def events(self):
        """Tous les événements reçus, puis les mêmes une fois écartés les id déjà vus."""
        raw = [json.loads(p) for _, p in self.messages("event")]
        kept = {e["id"]: e for e in reversed(raw)}
        return raw, [e for i, e in enumerate(raw) if e["id"] in kept and e["id"] not in [r["id"] for r in raw[:i]]]

    def sign(self, action, challenge=None, key=None):
        text = f"{action} {challenge or self.state()['challenge']}"
        return f"{text} {hmac.new(key or self.key, text.encode(), hashlib.sha256).hexdigest()}"

    def publish(self, order, *options, account=None):
        subprocess.run(["mosquitto_pub", *(account or self.account), "-q", "1", "-t", "alarme/order", "-m", order, *options], check=True)

    def order(self, order, *options):
        """Publie l'ordre et rend le résultat que l'ESP32 répond à celui-là, ou None."""
        since = time.monotonic()
        signature = order.split(" ")[-1] if order.count(" ") >= 2 else ""

        def result():
            replies = [json.loads(p) for _, p in self.messages("reply", since)]
            return next((r["result"] for r in replies if r["signature"] == signature), None)

        self.publish(order, *options)
        wait(result, 3)
        if result() == "OK":  # l'état qui suit porte le nouveau défi
            wait(lambda: self.state()["challenge"] != order.split(" ")[-2], 3)
        return result()


class Program:
    """Le vrai serveur (serveur/alarme), et un téléphone connecté. `patch` : de quoi le faire tomber à l'instant voulu."""
    RUN = "import os, sqlite3, sys\nfrom alarme import alarm\nfrom alarme.__main__ import main\nreal = alarm.Alarm._keep\n{}\nmain(sys.argv[1:])"

    def __init__(self, broker):
        self.folder = TMP / f"serveur{free_port()}"
        self.folder.mkdir()
        shutil.copy(broker.folder / "serveur.secrets", self.folder)
        self.broker, self.port, self.cookie = broker, free_port(), ""
        subprocess.run([sys.executable, "-m", "alarme", self.folder, "acces", "ajouter", "essai"], cwd=PREPARE.parents[1], check=True,
                       input="un mot de passe d'essai\n", text=True, stdout=subprocess.DEVNULL)

    def start(self, patch="pass"):
        arguments = [str(self.folder), "servir", "--broker", str(self.broker.local), "--http", str(self.port)]
        self.run = Lines([sys.executable, "-c", self.RUN.format(patch), *arguments], cwd=PREPARE.parents[1])
        return wait(lambda: self.run.find("Serving on") or self.run.process.poll() is not None, 10)

    def ask(self, method, path, body=None, **headers):
        phone = http.client.HTTPConnection("127.0.0.1", self.port, timeout=9)
        phone.request(method, path, body, {"Cookie": self.cookie, **headers})
        answer = phone.getresponse()
        return answer.status, answer.read().decode(), answer.getheader("Set-Cookie", "").split(";")[0]

    def login(self):
        status, _, self.cookie = self.ask("POST", "/login", urllib.parse.urlencode({"name": "essai", "password": "un mot de passe d'essai"}))
        return status == 303

    def get(self, path):
        status, text, _ = self.ask("GET", path)
        return json.loads(text) if status == 200 else {}

    def link(self):
        return self.get("/state").get("link")

    def order(self, order):
        """Envoie l'ordre comme la page, et rend le résultat de l'ESP32, ou l'erreur du serveur avec son code."""
        status, text, _ = self.ask("POST", "/order", order, **{"X-Alarme": "1"})
        answer = json.loads(text)
        return answer["result"] if status == 200 else f"{status} {answer['error']}"

    def history(self):
        """Les noms des événements gardés ; un `+N` devant celui avant lequel il en manque."""
        return [f"+{e['lost']} {e['e']}" if "lost" in e else e["e"] for e in self.get("/history")]


class Esp32(Lines):
    def __init__(self, port):
        super().__init__([str(TMP / "esp32")], env={**os.environ, "ALARME_PORT": str(port)})

    def tell(self, command):
        self.process.stdin.write(command + "\n")
        self.process.stdin.flush()

    def state(self):
        """L'état de l'alarme elle-même, sans passer par la liaison."""
        since = time.monotonic()
        self.tell("etat")
        wait(lambda: self.find("ETAT", since), 3)
        return next((line.split()[1] for t, line in list(self.lines) if t >= since and line.startswith("ETAT")), None)


class Network:
    """Le réseau entre l'ESP32 et le broker : `cut` coupe et refuse ; `deaf`, ce que dit le broker n'arrive plus."""

    def __init__(self, target):
        self.target, self.cut, self.deaf, self.pairs = target, False, False, []
        self.listener = socket.create_server(("127.0.0.1", 0))
        self.port = self.listener.getsockname()[1]
        threading.Thread(target=self._accept, daemon=True).start()

    def _accept(self):
        while True:
            client, _ = self.listener.accept()
            if self.cut:
                client.close()
                continue
            broker = socket.create_connection(("127.0.0.1", self.target))
            self.pairs += [client, broker]
            threading.Thread(target=self._pump, args=(client, broker, False), daemon=True).start()
            threading.Thread(target=self._pump, args=(broker, client, True), daemon=True).start()

    def _pump(self, source, sink, from_broker):
        try:
            while data := source.recv(4096):
                if not (from_broker and self.deaf):
                    sink.sendall(data)
        except OSError:
            pass
        for s in (source, sink):
            s.close()

    def close(self):
        self.cut = True
        for s in self.pairs:
            try:
                s.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
        self.pairs = []


class Trial:
    def __init__(self, name):
        self.name, self.report, self.failures, self.watched = name, [], 0, []

    def detail(self):
        """DETAIL=1 : tout ce que l'ESP32 et le serveur ont vu, dans l'ordre."""
        lines = sorted((t, who, line) for who, source in self.watched for t, line in source.lines)
        return [f"    {t - lines[0][0]:7.2f} {who} {line}" for t, who, line in lines]

    def expect(self, ok, what):
        self.report.append(f"  {'OK  ' if ok else 'ECHEC'} {what}")
        self.failures += not ok


def names(events):
    return [e["e"] for e in events]


def consecutive(events):
    """Une seule série, des rangs qui se suivent depuis 0 : rien ne manque."""
    return [e["id"] for e in events] == [f"{events[0]['id'][:8]}-{i}" for i in range(len(events))] if events else False


def ready(trial, server, esp32):
    trial.watched = [("esp32  ", esp32), ("serveur", server.sub)]
    trial.expect(wait(lambda: server.messages("presence") and server.state().get("challenge"), 10), "connecte, present, etat et defi recus")


def essai_ordres(t):
    broker = Broker()
    server, esp32 = Server(broker), Esp32(broker.port)
    ready(t, server, esp32)
    arm = server.sign("ARM")
    t.expect(server.order(arm) == "OK" and esp32.state() == "CALM", "un ordre bien signe arme")
    t.expect(wait(lambda: server.state()["state"] == "CALM", 2), "l'etat arme arrive au serveur")
    t.expect(server.order(server.sign("DISARM", key=bytes(32))) == "SIGNATURE" and esp32.state() == "CALM", "signe par une autre cle : refuse")
    esp32.tell("pir 1")
    t.expect(wait(lambda: server.state()["state"] == "MOTION", 2), "le mouvement arrive au serveur")
    esp32.tell("pir 0")
    esp32.tell("fige 6000")
    time.sleep(0.2)
    since, disarm = time.monotonic(), server.sign("DISARM")
    t.expect(server.order(disarm) == "OK" and wait(lambda: server.messages("state", since) and server.state()["state"] == "DISARMED", 2),
             f"desarme en {time.monotonic() - since:.1f} s, loop() figee")
    time.sleep(6)
    t.expect(esp32.state() == "DISARMED", "desarme pour de bon")
    t.expect(server.order(arm) == "STALE" and esp32.state() == "DISARMED", "le premier ordre, rejoue : refuse")
    t.expect(server.order("DISARM") == "FORMAT" and server.order("x" * 1500) == "FORMAT", "sans signature, ou trop long : refuse")
    old = server.sign("ARM")
    # Gardé par le broker (-r), qui le livrera à chaque nouvelle connexion
    t.expect(server.order(old, "-r") == "OK" and server.order(server.sign("DISARM")) == "OK", "arme puis desarme")
    # Le mot de passe de l'ESP32, volé, ne permet pas d'envoyer un ordre
    password = re.search(r'MQTT_PASSWORD "(\w+)"', (broker.folder / "MqttConfig.h").read_text())[1]
    since = time.monotonic()
    server.publish(server.sign("ARM"), account=["-h", "127.0.0.1", "-p", str(broker.local), "-u", "alarme", "-P", password])
    time.sleep(1)
    t.expect(not server.messages("reply", since) and esp32.state() == "DISARMED", "envoye avec le compte de l'ESP32 : le broker le jette")
    broker.run.stop(signal.SIGTERM)  # il sauvegarde ce qu'il garde
    since = time.monotonic()
    broker.start()
    t.expect(wait(lambda: server.messages("reply", since), 15), "broker redemarre : l'ESP32 revient seul")
    replies = [json.loads(p)["result"] for _, p in server.messages("reply", since)]
    t.expect(replies == ["STALE"] and esp32.state() == "DISARMED", "l'ordre garde par le broker, livre a la reconnexion : refuse")
    late = server.sign("ARM")
    time.sleep(21)
    t.expect(server.order(late) == "STALE" and esp32.state() == "DISARMED", "un ordre retenu 21 s : refuse")
    t.expect(server.order(server.sign("ARM")) == "OK", "le defi suivant marche")
    delays = lambda: (server.state()["entryDelay"], server.state()["exitDelay"])
    t.expect(server.order(server.sign("DELAYS 45 60")) == "OK" and wait(lambda: delays() == (45, 60), 2), "un ordre signe regle les delais, et l'etat les donne")
    t.expect(server.order(server.sign("DELAYS 9 60")) == "BOUNDS" and server.order(server.sign("DELAYS 45 0", key=bytes(32))) == "SIGNATURE" and delays() == (45, 60),
             "hors bornes, ou signe par une autre cle : refuse, rien ne change")
    raw, events = server.events()
    t.expect(names(events) == ["BOOT_SOFTWARE", "ALARM_ON", "MOTION_START", "MOTION_STOP", "ALARM_OFF", "ALARM_ON", "ALARM_OFF", "ALARM_ON"] and consecutive(events),
             "chaque evenement recu, dans l'ordre")
    t.expect(len(raw) == len(events), "aucun en double")


def essai_coupures(t):
    """Accusés perdus, puis réseau coupé plus longtemps que le client MQTT ne garde un message."""
    broker = Broker()
    network = Network(broker.port)
    server, esp32 = Server(broker), Esp32(network.port)
    ready(t, server, esp32)
    t.expect(server.order(server.sign("ARM")) == "OK", "arme")
    wait(lambda: len(server.events()[0]) == 2, 3)
    network.deaf = True
    moved = time.monotonic()
    esp32.tell("pir 1")
    t.expect(wait(lambda: names(server.events()[1])[-1] == "MOTION_START", 3), "accuses perdus : le mouvement est arrive, l'ESP32 l'ignore")
    t.expect(wait(lambda: esp32.find("ALERTE DECLENCHEE"), 12), "alerte pendant ce temps")
    alert = esp32.find("ALERTE DECLENCHEE") - moved
    t.expect(9.9 <= alert <= 10.4, f"a l'heure : {alert:.2f} s apres le mouvement, pour 10 s")
    esp32.tell("pir 0")
    network.close()
    time.sleep(33)
    t.expect("offline" == server.messages("presence")[-1][1], "coupe : absent chez le broker")
    network.cut = network.deaf = False
    t.expect(wait(lambda: names(server.events()[1])[-1:] == ["ALERT_START"], 20), "reseau revenu : l'alerte arrive")
    t.expect(server.order(server.sign("DISARM")) == "OK", "desarme")
    wait(lambda: names(server.events()[1])[-1] == "ALARM_OFF", 5)
    raw, events = server.events()
    t.expect(names(events) == ["BOOT_SOFTWARE", "ALARM_ON", "MOTION_START", "ALERT_START", "ALARM_OFF"] and consecutive(events), "chaque evenement, une fois les id deja vus ecartes")
    doubles = len(raw) - len(events)
    t.expect(1 <= doubles <= 4, f"{doubles} double(s), de meme id : un accuse perdu ne se distingue pas d'un message perdu")
    t.expect(server.messages("presence")[-1][1] == "online" and server.state()["state"] == "DISARMED", "present, etat a jour")


def essai_redemarrage(t):
    """L'ESP32 plante serveur injoignable : ce qui attendait et le redémarrage arrivent ensuite, leurs numéros à la suite."""
    broker = Broker()
    network = Network(broker.port)
    server, esp32 = Server(broker), Esp32(network.port)
    ready(t, server, esp32)
    t.expect(server.order(server.sign("ARM")) == "OK" and wait(lambda: len(server.events()[1]) == 2, 3), "arme, l'evenement recu")
    network.close()
    esp32.tell("pir 1")
    t.expect(wait(lambda: esp32.find("Mouvement detecte"), 3) and len(server.events()[1]) == 2, "mouvement serveur injoignable : il attend")
    esp32.tell("redemarre 4")  # ESP_RST_PANIC
    t.expect(wait(lambda: esp32.find("etat restaure : mouvement"), 3), "plantage : redemarre, delai d'entree en cours")
    network.cut = False
    t.expect(wait(lambda: names(server.events()[1]) == ["BOOT_SOFTWARE", "ALARM_ON", "MOTION_START", "BOOT_CRASH"], 9), "le mouvement d'avant, puis le plantage")
    raw, events = server.events()
    t.expect(consecutive(events) and events[3]["t"] >= events[2]["t"], "leurs numeros suivent ceux d'avant le redemarrage, rien ne manque")


def essai_disparition(t):
    """Gelé sans fermer sa connexion : ce que voit le broker d'une coupure de courant.

    Le broker ne contrôle les absences que toutes les 6 s environ : le délai dépend de l'instant où l'ESP32 disparaît dans
    ce cycle. Six couples, décalés d'une seconde, le parcourent."""
    vanished = {}

    def vanish(offset):
        broker = Broker()
        server = Server(broker)
        time.sleep(offset)
        esp32 = Esp32(broker.port)
        wait(lambda: server.state().get("challenge"), 10)
        time.sleep(2)
        since = time.monotonic()
        esp32.process.send_signal(signal.SIGSTOP)
        gone = wait(lambda: server.messages("presence")[-1][1] == "offline", 40)
        vanished[offset] = (time.monotonic() - since if gone else 999, broker, server, esp32)

    threads = [threading.Thread(target=vanish, args=(offset,)) for offset in range(6)]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()
    delays = [vanished[offset][0] for offset in sorted(vanished)]
    t.expect(len(delays) == 6 and max(delays) <= 23, f"declare absent en {min(delays):.1f} a {max(delays):.1f} s selon l'instant, pour 23 s au plus")
    _, broker, server, esp32 = vanished[0]
    t.watched = [("esp32  ", esp32), ("serveur", server.sub)]
    fresh = Server(broker)
    t.expect(wait(lambda: fresh.messages("presence"), 3) and fresh.messages("presence")[0][1] == "offline" and fresh.state()["state"] == "DISARMED",
             "un serveur qui arrive ensuite le sait aussi, et lit le dernier etat")
    esp32.process.send_signal(signal.SIGCONT)
    t.expect(wait(lambda: server.messages("presence")[-1][1] == "online", 15), "revenu : present")
    time.sleep(1)
    t.expect(server.messages("presence")[-1][1] == "online" and server.order(server.sign("ARM")) == "OK", "et le reste, ses ordres aussi")


def essai_serveur_absent(t):
    """Le serveur s'arrête : le broker lui garde les événements, s'il s'est abonné avec un nom et une session gardée."""
    broker = Broker()
    server, esp32 = Server(broker, ["-c", "-i", "serveur-essai"]), Esp32(broker.port)
    ready(t, server, esp32)
    order = server.sign("ARM")
    server.sub.stop()
    server.publish(order)
    wait(lambda: esp32.state() == "CALM", 3)
    time.sleep(1)
    server.listen()
    t.expect(wait(lambda: names(server.events()[1]) == ["BOOT_SOFTWARE", "ALARM_ON"], 5), "l'armement, survenu serveur arrete, lui parvient a son retour")


def essai_programme(t):
    """Le vrai serveur, arrêté et relancé sans prévenir pendant que l'alarme parle."""
    broker = Broker()
    program = Program(broker)
    t.expect(program.start() and program.login() and program.link() == "unknown", "demarre avant l'ESP32 ; un telephone se connecte")
    server, esp32 = Server(broker), Esp32(broker.port)
    ready(t, server, esp32)
    t.watched.append(("program", program.run))
    t.expect(wait(lambda: program.link() == "online" and program.history() == ["BOOT_SOFTWARE"], 3), "l'ESP32 present, son demarrage garde")
    t.expect(server.order(server.sign("ARM")) == "OK" and wait(lambda: program.get("/state")["state"] == "CALM", 2), "arme : l'etat suit")

    talking, given = threading.Event(), ["BOOT_SOFTWARE", "ALARM_ON"]

    def talk():
        while not talking.is_set():
            action = "DISARM" if given[-1] == "ALARM_ON" else "ARM"
            if server.order(server.sign(action)) == "OK":
                given.append("ALARM_OFF" if action == "DISARM" else "ALARM_ON")

    talker = threading.Thread(target=talk)
    talker.start()
    for pause in (0.3, 0.9, 1.7):
        program.run.stop()
        time.sleep(pause)
        program.start()
        time.sleep(1)
    talking.set()
    talker.join()
    t.expect(len(given) >= 20 and wait(lambda: program.history() == given, 5), f"tue trois fois pendant {len(given)} evenements : chacun garde, une fois, dans l'ordre")
    t.expect(program.link() == "online", "le telephone est reste connecte")

    if given[-1] == "ALARM_ON":
        server.order(server.sign("DISARM"))
        given.append("ALARM_OFF")
        wait(lambda: program.history() == given, 3)
    broker.run.stop(signal.SIGTERM)
    before = len(program.history())
    esp32.tell("arme")
    t.expect(wait(lambda: program.run.find("Broker injoignable"), 5) and len(program.history()) == before, "broker arrete : dit, l'historique repond")
    broker.start()
    t.expect(wait(lambda: program.history() == [*given, "ALARM_ON"], 20), "broker revenu : ce qui s'est passe entre-temps arrive")
    wait(lambda: program.link() == "online", 5)
    t.expect(program.order(server.sign("DISARM", program.get("/state")["challenge"])) == "OK" and esp32.state() == "DISARMED", "et le telephone desarme")
    esp32.stop()
    t.expect(wait(lambda: program.link() == "offline", 3), "ESP32 disparu : absent")
    program.run.stop()
    t.expect(program.start() and wait(lambda: program.link() == "offline", 3), "un serveur relance ensuite le sait aussi")


def essai_programme_tue(t):
    """Le vrai serveur tombe entre la réception d'un événement et son accusé."""
    broker = Broker()
    program = Program(broker)
    program.start()
    t.expect(wait(lambda: program.run.find("Connecté au broker : événements"), 5), "abonne une premiere fois")
    program.run.stop()
    dies = lambda: wait(lambda: program.run.process.poll() is not None, 10) and program.run.process.returncode == 9
    program.start("alarm.Alarm._keep = lambda self, event, now: os._exit(9)")
    server, esp32 = Server(broker), Esp32(broker.port)
    ready(t, server, esp32)
    t.expect(dies(), "tue en recevant un evenement, avant de l'ecrire")
    program.start("alarm.Alarm._keep = lambda self, event, now: (real(self, event, now), os._exit(9))")
    t.expect(dies(), "il le recoit de nouveau ; tue apres l'avoir ecrit, avant l'accuse")
    program.start()
    t.expect(program.login() and wait(lambda: program.history() == ["BOOT_SOFTWARE"], 3), "relance : l'evenement est la")
    time.sleep(1)
    t.expect(program.history() == ["BOOT_SOFTWARE"], "une seule fois")
    program.run.stop()

    program.start("""
failures = [1]
def _keep(self, event, now):
    if failures and failures.pop():
        raise sqlite3.OperationalError("database or disk is full")
    real(self, event, now)
alarm.Alarm._keep = _keep""")
    wait(lambda: program.run.find("Connecté au broker : événements"), 5)
    t.expect(server.order(server.sign("ARM")) == "OK" and wait(lambda: program.run.find("disk is full"), 3), "une ecriture refusee se dit")
    t.expect(program.history() == ["BOOT_SOFTWARE"], "le telephone a toujours l'historique")
    t.expect(wait(lambda: program.history() == ["BOOT_SOFTWARE", "ALARM_ON"], 10), "l'evenement revient, et s'ecrit")


def essai_programme_commande(t):
    """Un téléphone arme et désarme par le vrai serveur ; ce qui ne va pas se distingue."""
    broker = Broker()
    program = Program(broker)
    program.start()
    server, esp32 = Server(broker), Esp32(broker.port)
    ready(t, server, esp32)
    t.watched.append(("program", program.run))
    program.login()
    wait(lambda: program.link() == "online", 5)
    challenge = lambda: program.get("/state")["challenge"]

    def renewed(old):
        return wait(lambda: challenge() != old, 3)

    arm = server.sign("ARM", challenge())
    since = time.monotonic()
    given = program.order(arm)
    took = time.monotonic() - since
    t.expect(given == "OK" and took < 0.5 and esp32.state() == "CALM", f"arme par le serveur, en {took:.2f} s")
    t.expect((program.folder / "essais-rates.log").exists(), "le fichier que lit fail2ban est la des le demarrage : sans lui, il s'arrete")
    renewed(arm.split(" ")[1])
    t.expect(program.order(arm) == "STALE", "le meme ordre, rejoue : perime")
    t.expect(program.order(server.sign("DISARM", challenge(), key=bytes(32))) == "SIGNATURE", "signe par une autre cle : refuse")
    t.expect(program.order(server.sign("CHECK", challenge())) == "ACTION" and esp32.state() == "CALM", "l'essai d'une cle ne change rien")
    disarm = server.sign("DISARM", challenge())
    answers = [program.ask("POST", "/order", disarm)[0], program.order(disarm + "0"), program.order("x" * 200)]
    cookie, program.cookie = program.cookie, ""
    answers.append(program.order(disarm))
    program.cookie = cookie
    t.expect(answers == [403, "400 order", "400 order", "401 login"] and esp32.state() == "CALM" and not any(p.startswith((disarm, "xx")) for _, p in server.messages("order")),
             "sans l'en-tete, mal forme ou sans session : rien ne part vers l'ESP32")
    t.expect(program.order(disarm) == "OK" and esp32.state() == "DISARMED", "le meme, comme la page l'envoie : desarme")

    # L'ESP32 gelé : ses réponses ne viennent pas, et chaque ordre retient un fil du serveur
    renewed(disarm.split(" ")[1])
    false = server.sign("ARM", challenge(), key=bytes(32))
    esp32.process.send_signal(signal.SIGSTOP)
    results = []
    crowd = [threading.Thread(target=lambda: results.append(program.order(false))) for _ in range(12)]
    since = time.monotonic()
    for thread in crowd:
        thread.start()
    time.sleep(0.5)
    asked = time.monotonic()
    known = program.link()
    took = time.monotonic() - asked
    for thread in crowd:
        thread.join()
    t.expect(known and took < 1, f"douze ordres sans reponse : l'etat repond toujours, en {took:.2f} s")
    t.expect(sorted(set(results)) == ["503 busy", "504 silent"] and results.count("504 silent") == 4 and 4.9 < time.monotonic() - since < 7,
             f"quatre attendent 5 s, les autres sont renvoyes aussitot : {sorted(results)}")
    esp32.process.send_signal(signal.SIGCONT)
    wait(lambda: program.order(false) in ("SIGNATURE", "STALE"), 10)

    # Le broker gelé puis relancé : l'ordre parti sans accusé est dit sans réponse, il ne doit pas repartir ensuite
    late = server.sign("ARM", challenge())
    broker.run.process.send_signal(signal.SIGSTOP)
    t.expect(program.order(late) == "504 silent", "broker gele : sans reponse")
    broker.run.stop()
    t.expect(wait(lambda: program.order(late) == "503 broker", 3), "broker arrete : dit a part, sans attendre")
    broker.start()
    t.expect(wait(lambda: program.link() == "online" and program.order(server.sign("CHECK", challenge())) == "ACTION", 20), "broker revenu : les ordres repassent")
    received = [line for _, line in broker.run.lines if "Received PUBLISH" in line and "'alarme/order'" in line]
    t.expect(received and not any("(d1," in line for line in received) and esp32.state() == "DISARMED", "l'ordre sans reponse n'est pas renvoye")


def essai_programme_disque_plein(t):
    """La base refuse un événement, qui revient sans fin : ni l'état ni les ordres ne doivent s'en apercevoir."""
    broker = Broker()
    program = Program(broker)
    program.start("""
def _keep(self, event, now):
    raise sqlite3.OperationalError("database or disk is full")
alarm.Alarm._keep = _keep""")
    server, esp32 = Server(broker), Esp32(broker.port)
    ready(t, server, esp32)
    program.login()
    wait(lambda: program.link() == "online", 5)
    results, links, end = [], set(), time.monotonic() + 25  # plus que la vie d'un défi
    while time.monotonic() < end:
        state = program.get("/state")
        links.add(state["link"])
        results.append(program.order(server.sign("ARM" if len(results) % 2 == 0 else "DISARM", state["challenge"])))
        wait(lambda: program.get("/state")["challenge"] != state["challenge"], 2)
        time.sleep(0.5)
    refused = sum("disk is full" in line for _, line in program.run.lines)
    t.expect(refused >= 3 and program.history() == [], f"la base refuse l'evenement, qui revient : {refused} fois en 25 s")
    t.expect(len(results) >= 20 and set(results) == {"OK"} and links == {"online"}, f"{results.count('OK')} ordres sur {len(results)} passent pendant ce temps, l'etat reste frais")


def navigateur_page(t):
    """Du bouton de la vraie page, dans Chromium, à l'ESP32 simulé."""
    broker = Broker()
    program = Program(broker)
    program.start()
    server, esp32 = Server(broker), Esp32(broker.port)
    ready(t, server, esp32)
    folder = program.folder / "telephone"
    folder.mkdir()

    def phone(step):
        done = subprocess.run(["node", HERE.parent / "web/telephone.js", str(program.port), folder, step], capture_output=True, text=True,
                              env={**os.environ, "CLE_DES_ORDRES": server.key.hex()})
        t.report += done.stdout.splitlines()[:-1] + done.stderr.splitlines()
        return done.returncode == 0

    t.expect(phone("arme") and esp32.state() == "CALM", "le bouton de la page a arme l'ESP32")
    esp32.tell("pir 1")
    t.expect(phone("desarme") and esp32.state() == "DISARMED" and not esp32.find("ALERTE DECLENCHEE"), "le navigateur relance l'a desarme, avant l'alerte")
    delays = lambda: (server.state()["entryDelay"], server.state()["exitDelay"])
    t.expect(phone("delais") and delays() == (45, 60), "la page a change les delais de l'ESP32")
    esp32.stop()
    t.expect(phone("absente"), "l'ESP32 disparu")


def essai_ordre_a_la_main(t):
    """serveur/ordre.py, que le guide de la séance d'essais fait lancer."""
    broker = Broker()
    server, esp32 = Server(broker), Esp32(broker.port)
    ready(t, server, esp32)

    def script(*arguments):
        done = subprocess.run([sys.executable, PREPARE.parents[1] / "ordre.py", broker.folder, *arguments], capture_output=True, text=True)
        return done.returncode, done.stdout.strip()

    follow = Lines([sys.executable, "-u", PREPARE.parents[1] / "ordre.py", broker.folder])
    t.expect(wait(lambda: follow.find("alarme/presence online") and follow.find('alarme/state {"state":"DISARMED"'), 3), "ordre.py suit l'alarme")
    t.expect(script("ARM") == (0, "Fait") and esp32.state() == "CALM", "ordre.py arme")
    t.expect(script("DISARM") == (0, "Fait") and esp32.state() == "DISARMED", "ordre.py desarme")
    t.expect(script("SIREN") == (1, "Refuse : ACTION"), "ordre inconnu : refuse, et dit")
    broker.run.stop(signal.SIGTERM)
    esp32.tell("arme")
    armed = time.strftime("%H:%M:%S")
    time.sleep(4)
    broker.start()
    shown = lambda: [line for _, line in follow.lines if '"e":"ALARM_ON"' in line]
    t.expect(wait(lambda: len(shown()) == 2, 15), "broker redemarre : ordre.py montre ce qui s'est passe entre-temps")
    t.expect(abs(sum(x * int(n) for x, n in zip((3600, 60, 1), shown()[-1][:8].split(":"))) - sum(x * int(n) for x, n in zip((3600, 60, 1), armed.split(":")))) <= 1,
             "a l'heure ou c'est arrive, pas a celle de la reception")
    esp32.stop()
    t.expect(script("ARM") == (1, "Pas de reponse de l'ESP32"), "ESP32 disparu : dit")
    (broker.folder / "cle-des-ordres").unlink()
    done = subprocess.run([sys.executable, PREPARE.parents[1] / "ordre.py", broker.folder, "ARM"], capture_output=True, text=True)
    t.expect(done.returncode == 1 and "elle est dans les telephones" in done.stderr, "cle effacee : dit")
    t.expect(not any("cle" in line for line in (broker.folder / "serveur.secrets").read_text().splitlines()), "le serveur n'a pas la cle")


def essai_mini_pc(t):
    """Le broker tel que serveur/README.md l'installe, sous le systemd et l'AppArmor de cette machine : ni un conteneur, ni les brokers des autres essais,
    lancés à la main dans leur dossier, ne montrent ce que le système lui refuse (T-0035)."""
    if os.environ.get("GITHUB_ACTIONS") != "true":
        return t.report.append("  non essaye : il installe un broker dans le systeme, ce qui ne se fait que sur une machine de CI")
    guide = (PREPARE.parents[1] / "README.md").read_text(encoding="utf-8")
    install, remove = (re.search(rf"^{start}.*?^```sh\n(.*?)^```$", guide, re.M | re.S)[1].replace("/opt/alarme/", f"{PREPARE.parents[2]}/")
                       for start in ("### 2\\. Le broker", r"\*\*Tout retirer\.\*\*"))
    broker, rules = Path("/var/lib/alarme-broker"), Path("/etc/apparmor.d/local/mosquitto")

    def sh(command):
        done = subprocess.run(["bash", "-ec", command], capture_output=True, text=True)
        return done.stdout.strip() if done.returncode == 0 else None

    def follow(block):
        for line in block.splitlines():
            t.expect(sh(line) is not None, line)

    def unit(name):
        return sh(f"systemctl show -p {name} --value alarme-broker")

    def client(tool, user, password, *arguments):
        return subprocess.run([tool, "-h", "127.0.0.1", "-p", "18830", "-u", user, "-P", password, *arguments], capture_output=True, text=True).stdout.strip()

    def kept():
        return client("mosquitto_sub", "serveur", server, "-W", "3", "-t", "alarme/state")

    def refused():
        """Ce qu'AppArmor a refusé à Mosquitto depuis le début, hors des brokers des autres essais."""
        return sh(f"sudo journalctl --since=@{since} -o cat --no-pager | grep 'apparmor=\"DENIED\".*profile=\"mosquitto\"' | grep -v /tmp/alarme-mqtt- || true")

    def boot():
        """Ce que fait le système à son démarrage : charger le profil, compilé la fois d'avant si aucun de ses fichiers n'est plus récent."""
        t.expect(sh(f"sudo apparmor_parser -r -W {profile}") is not None, "AppArmor recharge le profil, comme au demarrage de la machine")

    profile = rules.parents[1] / "mosquitto"
    confined = profile.is_file() and sh("aa-enabled") is not None
    name = re.search(r'^PRETTY_NAME="(.*)"$', Path("/etc/os-release").read_text(), re.M)[1]
    t.report.append(f"  {name} {'enferme' if confined else 'laisse libre'} Mosquitto par AppArmor")
    # Réussi, un essai ne s'affiche nulle part : c'est son succès, dans la copie publique, qui dit que le broker démarre là où le système l'enferme. « Firmware »,
    # lancé à la main, tourne sous Ubuntu 24.04, qui ne l'enferme pas
    if os.environ.get("GITHUB_REPOSITORY", "").endswith("/Systeme_Alarme"):
        t.expect(confined, "cette machine, celle de la copie publique, l'enferme : sinon, cet essai ne montre rien")
    before, since = rules.read_text() if rules.is_file() else None, int(time.time())
    try:
        follow(install)
        up = wait(lambda: sh("ss -tlnH 'sport = :18830'"), 10)
        t.expect(up and unit("NRestarts") == "0", "le broker installe par le guide demarre du premier coup")
        if confined:
            boot()
            t.expect(sh(f"sudo cat /proc/{unit('MainPID')}/attr/current") == "mosquitto (enforce)", "sous le profil du systeme, applique")
        esp32 = re.search(r'MQTT_PASSWORD "(\w+)"', sh(f"sudo cat {broker}/MqttConfig.h"))[1]
        server = sh(f"sudo cat {broker}/serveur.secrets").split("=")[1]
        client("mosquitto_pub", "alarme", esp32, "-q", "1", "-r", "-t", "alarme/state", "-m", "garde")
        t.expect(kept() == "garde", "il recoit, et rend")
        sh("sudo systemctl restart alarme-broker")
        t.expect(wait(lambda: kept() == "garde", 10), "redemarre, il a garde sa base")
        if confined:
            lines = refused()
            t.expect(lines == "", f"AppArmor ne lui a rien refuse {lines}")

        follow(remove)
        t.expect((rules.read_text() if rules.is_file() else None) == before, "tout retire : les regles d'AppArmor sont celles d'avant")
        if confined:  # la contre-épreuve : sans cette règle, il ne démarre pas, même au démarrage suivant, où un fichier de règles disparu ne se voit pas
            sh(f"sudo touch -cd yesterday {rules}")
            boot()
            sh("sudo systemctl start alarme-broker")
            t.expect(wait(lambda: int(unit("NRestarts")) > 0, 10) and "/var/lib/alarme-broker/mosquitto.conf" in refused(),
                     "sans la regle, le meme broker ne demarre pas : AppArmor lui refuse sa configuration")
    finally:
        sh(f"sudo systemctl disable --now alarme-broker; sudo {PREPARE.parent}/apparmor.sh ferme; "
           f"sudo rm -rf {broker} /etc/systemd/system/alarme-broker.service /etc/systemd/system/alarme.service; sudo systemctl daemon-reload")


def essai_imposteur(t):
    """Un autre broker à la même adresse, avec un autre certificat."""
    impostor = Broker(stranger=True)
    esp32 = Esp32(impostor.port)
    t.expect(wait(lambda: esp32.find("[Liaison] Echec : certificat du serveur refuse"), 10), "certificat inconnu : refuse, et dit")
    time.sleep(6)
    t.expect(not any("New client connected" in line for _, line in impostor.run.lines), "le mot de passe n'est jamais donne a l'imposteur")
    t.expect(sum("certificat" in line for _, line in esp32.lines) == 1, "dit une fois, pas a chaque essai")


def essai_mot_de_passe(t):
    broker = Broker()
    subprocess.run(["mosquitto_passwd", "-b", broker.folder / "passwd", "alarme", "autre"], check=True, capture_output=True)
    broker.run.process.send_signal(signal.SIGHUP)
    esp32 = Esp32(broker.port)
    t.expect(wait(lambda: esp32.find("[Liaison] Echec : identifiant ou mot de passe refuse"), 10), "mot de passe refuse : dit")


def essai_muet(t):
    """Une adresse qui accepte la connexion et ne répond jamais : l'alarme marche comme sans serveur."""
    mute = socket.create_server(("127.0.0.1", 0))
    esp32 = Esp32(mute.getsockname()[1])
    esp32.tell("arme")
    wait(lambda: esp32.state() == "CALM", 5)
    moved = time.monotonic()
    esp32.tell("pir 1")
    alerted = wait(lambda: esp32.find("ALERTE DECLENCHEE"), 12)
    delay = (esp32.find("ALERTE DECLENCHEE") or 0) - moved
    t.expect(alerted and 9.9 <= delay <= 10.4, f"alerte a l'heure : {delay:.2f} s apres le mouvement, pour 10 s")
    t.expect(wait(lambda: esp32.find("[Liaison] Echec : serveur injoignable"), 25), "serveur muet : dit")


def run(trial, function):
    try:
        function(trial)
        if trial.failures and os.environ.get("DETAIL"):
            trial.report += trial.detail()
    except Exception as error:  # un essai qui casse est un échec, pas un silence
        trial.expect(False, f"interrompu : {type(error).__name__} {error}")
    with OUTPUT:
        print(f"Essai {trial.name}", *trial.report, sep="\n", flush=True)


def main():
    trials = {name[6:]: f for name, f in globals().items() if name.startswith("essai_")}
    chosen = sys.argv[1:] or list(trials)
    trials["page"] = navigateur_page
    subprocess.run([PREPARE, REFERENCE, "127.0.0.1"], check=True, stdout=subprocess.DEVNULL)
    config = (REFERENCE / "MqttConfig.h").read_text()
    built = TMP / "MqttConfig.h"
    built.write_text("#include <stdlib.h>\n" + re.sub(r"MQTT_PORT .*", 'MQTT_PORT atoi(getenv("ALARME_PORT"))', config))
    subprocess.run([HERE / "build.sh", built, TMP / "esp32"], check=True)
    results = [Trial(name) for name in chosen]
    threads = [threading.Thread(target=run, args=(t, trials[t.name]), name=t.name) for t in results]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()
    failures = sum(t.failures for t in results)
    print("Tous les essais passent" if not failures else f"ECHEC : {failures}")
    return 1 if failures else 0


if __name__ == "__main__":
    try:
        code = main()
    finally:
        for group in STARTED:
            try:
                os.killpg(group, signal.SIGKILL)
            except ProcessLookupError:
                pass
        shutil.rmtree(TMP, ignore_errors=True)
    sys.exit(code)
