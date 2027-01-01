#!/usr/bin/env python3
"""Le guide d'installation, serveur/README.md, suivi tel qu'il est écrit dans un mini PC neuf (T-0023) : un conteneur Docker où tournent
systemd, un Caddy qui sert un autre site, et fail2ban. Ses blocs `sh` sont lancés dans l'ordre, et rien d'autre ; l'adresse
du dépôt mène ici à une copie locale, donc le clone de l'étape 1 n'est pas essayé. Un téléphone, dans Chromium, passe ensuite par le résultat.

  essai.py [image]             avec un ESP32 simulé hors du mini PC, comme le vrai ; ubuntu:24.04 par défaut ; 2 min
  essai.py distance [image]    la partie « Sans l'ESP32, ou à distance » : l'ESP32 simulé que l'humain lance sur le mini PC (T-0024) ; 2 min

L'un après l'autre : un réseau Docker qui apparaît ou disparaît fait abandonner à Chromium la page qu'il charge. Demande Docker, node et
Playwright, et tools/verif/mqtt/setup.sh lancé avant pour le premier. Ne montre pas : le certificat (celui d'ici est fait par Caddy, sans
Let's Encrypt), la box et sa redirection, le pare-feu.
"""
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
AWAY = sys.argv[1:2] == ["distance"]
MACHINE, OUTSIDER = ("alarme-distance", None) if AWAY else ("alarme-essai", "alarme-etranger")
SUBNET = "172.31.232" if AWAY else "172.31.231"
ADDRESS, STRANGER = f"{SUBNET}.50", f"{SUBNET}.66"
SITE, PASSWORD = "alarme.localhost", "un mot de passe d'essai"  # un nom que le navigateur cherche sur cette machine-ci
TMP = Path(tempfile.mkdtemp(prefix="alarme-installation-"))
RELAY = socket.create_server(("127.0.0.1", 0))
failures = []


def docker(*arguments, check=True, **options):
    return subprocess.run(["docker", *map(str, arguments)], capture_output=True, text=True, check=check, **options)


def inside(command, machine=MACHINE, typed=""):
    """Une commande tapée sur le mini PC ; rend sa sortie, ou None si elle échoue."""
    done = docker("exec", "-i", machine, "bash", "-c", command, check=False, input=typed)
    inside.error = done.stderr
    return done.stdout.strip() if done.returncode == 0 else None


def expect(ok, what):
    print(f"  {'OK  ' if ok else 'ECHEC'} {what}", flush=True)
    if not ok:
        failures.append(what)


def wait(condition, seconds):
    end = time.monotonic() + seconds
    while not (found := condition()) and time.monotonic() < end:
        time.sleep(0.3)
    return found


def guide(title):
    """Les blocs `sh` d'une partie du guide, avec les valeurs de ce mini PC."""
    text = (ROOT / "serveur/README.md").read_text(encoding="utf-8")
    part = re.search(rf"^## {title}\n(.*?)(?=^## )", text, re.M | re.S)[1]
    part = part.replace("alarme.exemple.fr/'", f"{SITE}/'").replace("192.168.1.50", ADDRESS)
    return re.findall(r"^```sh\n(.*?)^```$", part, re.M | re.S)


def follow(blocks):
    for block in blocks:
        for line in block.splitlines():
            out = inside(line, typed=PASSWORD + "\n")
            optional = "grep -q '^v\\?2" in line  # ne vaut que pour une version de Caddy
            expect(out is not None or optional, line if len(line) < 130 else line[:127] + "…")
            if out is None and not optional:
                print(inside.error[-1500:])
            if "curl" in line:
                expect(out == '{"error":"login"}', "le serveur repond, et demande de se connecter")


def phone(step, key):
    done = subprocess.run(["node", HERE.parent / "web/telephone.js", f"https://{SITE}:{RELAY.getsockname()[1]}", TMP, step], capture_output=True, text=True,
                          env={**os.environ, "CLE_DES_ORDRES": key, "NOM": "theo"})
    print(*done.stdout.splitlines()[:-1], *done.stderr.splitlines(), sep="\n")
    expect(done.returncode == 0, f"le telephone, par Caddy : {step}")


def relay():
    """Le port de cette machine qui mène à Caddy : le navigateur y trouve le site."""
    while True:
        phone, server = RELAY.accept()[0], socket.create_connection((ADDRESS, 443))
        for source, sink in ((phone, server), (server, phone)):
            threading.Thread(target=pump, args=(source, sink), daemon=True).start()


def pump(source, sink):
    try:
        while data := source.recv(65536):
            sink.sendall(data)
        sink.shutdown(socket.SHUT_WR)
    except OSError:
        pass


def caddy(path, *more, machine=MACHINE, site=SITE):
    """Une requête en HTTPS à Caddy ; rend le code et le corps."""
    return inside(f"curl -sk -m 5 --resolve {site}:443:{ADDRESS} -w '%{{http_code}}' {' '.join(more)} https://{site}{path}", machine=machine) or ""


def traces():
    """Ce qu'un essai pourrait laisser sur le mini PC : fichiers, utilisateurs, paquets, services, ports."""
    places = "/etc /home /opt /root /run /srv /tmp /usr /var"
    # Ce que systemd, apt et les journaux récrivent d'eux-mêmes
    noise = "/run/adduser /run/systemd /run/log /run/udev /var/log /var/cache /var/lib/apt /var/lib/dpkg /var/lib/systemd /var/lib/fail2ban"
    found = inside(f"find {places} \\( {' -o '.join('-path ' + n for n in noise.split())} \\) -prune -o -print; getent passwd; getent group; "
                   "dpkg-query -W -f '${Package}\\n'; systemctl list-units --all --no-legend --plain 'alarme*' | cut -c-60; ss -tlnH | awk '{print $4}' | grep -v '^127.0.0.11:'")  # le DNS de Docker
    return set(re.sub(r"systemd-private-\w+-(.*\.service-)\w{6}", r"\1", found).splitlines())  # un dossier temporaire change de nom à chaque départ


def seen_by_a_phone():
    """L'état et l'historique, tels que la page les reçoit une fois connectée."""
    login = f"curl -sk -o /dev/null -c /tmp/essai -H 'Sec-Fetch-Site: same-origin' --data-urlencode \"password={PASSWORD}\" -d name=theo"
    site = f"--resolve {SITE}:443:{ADDRESS} https://{SITE}"
    answers = inside(f"{login} {site}/login; curl -sk -b /tmp/essai {site}/state; echo; curl -sk -b /tmp/essai {site}/history; rm /tmp/essai")
    return [json.loads(answer) for answer in answers.splitlines()]


def away(install, key):
    """La partie « Sans l'ESP32, ou à distance » : l'ESP32 simulé, sur le mini PC lui-même."""
    print("Un ESP32 simule, sur le mini PC")
    tool = "sudo /opt/alarme/tools/verif/mqtt/simule.py"
    launch, motion, remove = guide("Sans l'ESP32, ou à distance")
    before = traces()
    expect(inside(f"{tool} mouvement") is None and "demarre d'abord" in inside.error, "pas encore lance : il le dit")
    follow([launch])
    if failures:
        return
    expect(inside("systemctl show -p User --value alarme-esp32-simule") == "alarme-esp32-simule" and inside("ps -o user= -C esp32") not in (None, "root"), "il ne tourne pas sous root")
    expect(inside(f"{tool} demarre") is None and "deja" in inside.error, "un second ne se lance pas")
    state, history = seen_by_a_phone()
    expect(state["link"] == "online" and (state["entryDelay"], state["exitDelay"]) == (30, 30), "la page le voit, avec les delais du vrai : 30 s et 30 s")
    readable = [f for f in inside("find /run /tmp /var -name MqttConfig.h -o -name esp32 -type f -o -name commandes 2> /dev/null").splitlines()
                if inside(f"sudo -u caddy cat '{f}' > /dev/null") is not None]
    expect(not readable, f"un autre utilisateur ne lit ni sa cle, ni son programme, ni ses commandes {readable or ''}")
    expect(inside('sudo /opt/alarme/serveur/ordre.py /var/lib/alarme-broker "DELAYS 30 0"') == "Fait", "sans delai de sortie, pour ne pas l'attendre ici")
    phone("arme", key)
    follow([motion])
    phone("desarme", key)
    expect(len(seen_by_a_phone()[1]) >= 4, "ce qu'il a fait est dans l'historique")

    print("Le mini PC perd le courant, puis revient")
    inside("systemctl kill -s USR1 alarme-broker; sleep 1; sync")  # il enregistre ce qu'il garde, comme il le fait chaque minute
    docker("kill", MACHINE), docker("start", MACHINE)
    expect(wait(lambda: inside("systemctl is-active alarme alarme-broker caddy") == "\n".join(["active"] * 3), 40), "tout repart, sauf l'ESP32 simule")
    kept = lambda: inside("timeout 3 sudo /opt/alarme/serveur/ordre.py /var/lib/alarme-broker; true")
    expect("alarme/presence online" in kept() and inside("pgrep -x esp32") is None, "le broker le croit encore la")
    follow([remove])
    expect(kept() == "", "retire, le broker n'en garde rien")

    print("Relance, puis retire")
    follow([launch])
    follow([remove])
    expect(inside("sudo apt-get autoremove -y --purge g++ make") is not None, "g++ et make enleves")
    expect(wait(lambda: caddy("/state") == '{"error":"login"}401', 10), "le serveur est reparti")
    state, history = seen_by_a_phone()
    expect(state["link"] == "unknown" and "state" not in state and history == [], f"la page est comme apres l'installation : {state}")
    expect(kept() == "", "le broker n'en garde rien")
    after = traces()
    expect(after == before, f"rien de plus ni de moins qu'avant sur le mini PC {sorted(after ^ before)[:20] or ''}")
    expect(inside(f"{tool} retire") is not None, "le retirer deux fois ne casse rien")
    follow([install[next(i for i, block in enumerate(install) if "sudo rm" in block)]])
    expect(inside(f"grep -rl {key} /etc /home /opt /root /run /tmp /usr /var") is None, "la cle effacee n'est plus nulle part sur le mini PC")


def main():
    images = sys.argv[1 + AWAY:]
    base = images[0] if images else "ubuntu:24.04"
    print(f"Installation dans {base}")
    image = docker("build", "-q", "--build-arg", f"BASE={base}", HERE).stdout.strip()
    # Le dépôt tel qu'il est ici, à l'adresse que le guide fait cloner ; une version de plus viendra pour la mise à jour
    depot = TMP / "depot"
    files = subprocess.run(["git", "ls-files", "-co", "--exclude-standard"], cwd=ROOT, capture_output=True, text=True, check=True).stdout.splitlines()
    for name in files:
        if (ROOT / name).is_file():
            (depot / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy(ROOT / name, depot / name)
    git = lambda *a: subprocess.run(["git", "-c", "user.name=essai", "-c", "user.email=essai@invalid", "-c", "core.hooksPath=/dev/null", *a], cwd=depot, check=True, capture_output=True)
    git("init", "-q", "-b", "main"), git("add", "-A"), git("commit", "-qm", "essai")
    docker("network", "create", "--subnet", f"{SUBNET}.0/24", MACHINE)
    docker("run", "-d", "--name", MACHINE, "--network", MACHINE, "--ip", ADDRESS, "--privileged", "--cgroupns=private",
           "--tmpfs", "/run", "--tmpfs", "/tmp", "-v", f"{depot}:/depot", image)
    if OUTSIDER:
        docker("run", "-d", "--name", OUTSIDER, "--network", MACHINE, "--ip", STRANGER, image, "sleep", "infinity")
    expect(wait(lambda: inside("systemctl is-system-running") == "running", 30), "un mini PC neuf, avec systemd, demarre")
    inside("git config --system url./depot.insteadOf https://github.com/theodubus/Systeme_Alarme") if inside("command -v git") else inside(
        "printf '[url \"/depot\"]\\n\\tinsteadOf = https://github.com/theodubus/Systeme_Alarme\\n[safe]\\n\\tdirectory = *\\n' > /etc/gitconfig")
    # « Ne jamais bannir la maison » : cet ordinateur-ci, vu du conteneur
    inside(f"printf '[DEFAULT]\\nignoreip = 127.0.0.1/8 ::1 {SUBNET}.1\\n' > /etc/fail2ban/jail.local")
    if authority := os.environ.get("SSL_CERT_FILE"):  # un proxy re-signe le HTTPS de cette machine-ci : le conteneur passe par lui aussi
        docker("cp", authority, f"{MACHINE}:/usr/local/share/ca-certificates/essai.crt")
        inside("update-ca-certificates")

    install = guide("Installer")
    erase = next(i for i, block in enumerate(install) if "sudo rm" in block)
    follow(install[:erase])
    key = inside("cat /var/lib/alarme-broker/cle-des-ordres")
    expect(caddy("/", site="autre.essai") == "un autre site200", "l'autre site marche toujours")
    expect("Se connecter" in caddy("/") and caddy("/state") == '{"error":"login"}401', "l'alarme repond a son nom, derriere Caddy")
    threading.Thread(target=relay, daemon=True).start()
    if AWAY:
        away(install, key)
        print("Tout passe" if not failures else f"{len(failures)} echec(s)")
        return 1 if failures else 0

    print("Qui peut quoi")
    for user in ("alarme", "mosquitto", "caddy"):
        for path in ("cle-des-ordres", "MqttConfig.h"):
            expect(inside(f"sudo -u {user} cat /var/lib/alarme-broker/{path}") is None, f"{user} ne lit pas {path}")
    expect(inside("sudo -u caddy ls /var/lib/alarme") is None, "caddy ne lit pas les donnees de l'alarme")
    expect(inside("pid=$(systemctl show -p MainPID --value alarme); test $(stat -c %U /proc/$pid) = alarme && "
                  "nsenter -t $pid -m -- sudo -u alarme sh -c 'for f in $(find /opt/alarme/serveur -type f) /etc/passwd; do test -w $f && exit 1; done; test -w /var/lib/alarme'") is not None,
           "le serveur tourne sous alarme, et n'ecrit ni son programme ni sa page, seulement ses donnees")
    listening = inside("ss -tlnH | awk '{print $4}'").split()
    expect("127.0.0.1:18831" in listening and "127.0.0.1:18830" in listening and not {"0.0.0.0:18831", "0.0.0.0:18830", "0.0.0.0:1883", "*:18831"} & set(listening),
           "du dehors, seuls Caddy et le port chiffre du broker s'ouvrent")

    print("L'ESP32 et un telephone")
    config = TMP / "MqttConfig.h"
    config.write_text(inside("cat /var/lib/alarme-broker/MqttConfig.h") + "\n")
    subprocess.run([HERE.parent / "mqtt/build.sh", config, TMP / "esp32"], check=True)
    follow([install[erase]])
    expect(inside("grep -rl " + key + " /var/lib /etc /opt") is None, "la cle effacee n'est plus nulle part sur le mini PC")
    esp32 = subprocess.Popen([TMP / "esp32"], stdin=subprocess.PIPE, stdout=open(TMP / "esp32.log", "w"), text=True, bufsize=1)
    try:
        expect(wait(lambda: "[Liaison] Connectee au serveur" in (TMP / "esp32.log").read_text(), 15), "l'ESP32 joint le broker, en TLS")
        expect("alarme/presence online" in inside("timeout 3 sudo /opt/alarme/serveur/ordre.py /var/lib/alarme-broker; true"), "ordre.py suit l'alarme, sans la cle")
        tool = "sudo /opt/alarme/tools/verif/mqtt/simule.py"
        expect(inside(f"{tool} demarre") is None and "deja relie" in inside.error, "l'ESP32 simule du mini PC ne prend pas la place du vrai")
        expect("un vrai ESP32 y est relie" in (inside(f"{tool} retire") or ""), "et son retrait laisse au broker ce qui vient du vrai")
        expect("alarme/state" in inside("timeout 3 sudo /opt/alarme/serveur/ordre.py /var/lib/alarme-broker; true"), "l'etat du vrai y est encore")
        phone("arme", key)
        esp32.stdin.write("pir 1\n")
        phone("desarme", key)

        print("fail2ban")
        inside("fail2ban-client set alarme maxretry 5")  # dix essais prendraient cinq minutes : le serveur les freine déjà
        wrong = ("-H 'Sec-Fetch-Site: same-origin'", "-d 'name=theo&password=faux'")
        codes = [caddy("/login", *wrong, "-o /dev/null", machine=OUTSIDER) for _ in range(5)]
        banned = wait(lambda: STRANGER in (inside("fail2ban-client status alarme") or ""), 10)
        expect(codes == ["401"] * 5 and banned, f"un etranger qui essaie des mots de passe est banni : {codes}")
        expect(wait(lambda: caddy("/", "-o /dev/null", machine=OUTSIDER) in ("000", ""), 5), "il n'atteint plus aucun site")
        home = [subprocess.run(["curl", "-sk", "-o", "/dev/null", "-w", "%{http_code}", "--resolve", f"{SITE}:443:{ADDRESS}", "-d", "name=theo&password=faux",
                                f"https://{SITE}/login"], capture_output=True, text=True, env={**os.environ, "HTTPS_PROXY": "", "https_proxy": ""}).stdout for _ in range(5)]
        time.sleep(3)
        expect(home == ["401"] * 5 and f"{SUBNET}.1" not in inside("fail2ban-client status alarme").replace(STRANGER, ""), "la maison, elle, ne se bannit pas")
        phone("etat", key)
        expect(inside(f"fail2ban-client unban {STRANGER}") is not None and wait(lambda: caddy("/", "-o /dev/null", machine=OUTSIDER) == "200", 5), "debanni")

        print("Redemarrage du mini PC")
        docker("restart", "-t", "10", MACHINE)
        expect(wait(lambda: inside("systemctl is-active alarme alarme-broker caddy fail2ban") == "\n".join(["active"] * 4), 40), "tout repart seul")
        time.sleep(12)
        phone("etat", key)

        print("Mise a jour, puis retour en arriere")
        page = depot / "serveur/alarme/pages/page.html"
        page.write_text(page.read_text().replace("<h1>Alarme</h1>", "<h1>Alarme, version suivante</h1>"))
        git("commit", "-qa", "--amend", "-m", "suivante")  # comme la copie publique : un commit sans passé, à la place du précédent
        update, back, remove = guide("Ensuite")
        version = lambda: inside("cat /opt/alarme/serveur/alarme/pages/page.html").count("version suivante")
        follow([update])
        expect(version() == 1, "la version suivante est en place")
        time.sleep(3)
        phone("etat", key)
        follow([back])
        expect(version() == 0, "et repartie")
        time.sleep(3)
        phone("etat", key)
        noise = inside("journalctl -b -p warning -u alarme -u alarme-broker -u caddy -u fail2ban --no-pager -o cat | sort | uniq -c")
        print("Avertissements au journal :", noise or "aucun")

        print("Tout retirer")
        follow([remove])
        expect(inside("systemctl is-active alarme alarme-broker; true") == "inactive\ninactive", "les deux services sont arretes")
    finally:
        esp32.kill()
        esp32.wait()
    print("Tout passe" if not failures else f"{len(failures)} echec(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    code = 1
    try:
        code = main()
    finally:
        docker("rm", "-f", MACHINE, *([OUTSIDER] if OUTSIDER else []), check=False)
        docker("network", "rm", MACHINE, check=False)
        shutil.rmtree(TMP, ignore_errors=True)
    sys.exit(code)
