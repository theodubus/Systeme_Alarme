#!/usr/bin/env python3
"""Des requêtes laissées inachevées, sans mot de passe, ne privent pas un téléphone connecté (ADR-0011) : le vrai serveur derrière un
vrai Caddy, réglé par serveur/Caddyfile. Contre-épreuve : sans son réglage, le téléphone n'a plus de réponse.

  essai.py [caddy…]      les programmes Caddy à essayer, `caddy` par défaut ; environ 20 s
"""
import http.client
import os
import random
import re
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse
from pathlib import Path

SERVER = Path(__file__).resolve().parents[3] / "serveur"
SITE = (SERVER / "Caddyfile").read_text()
LINE = "request_buffers 8KB"
PASSWORD = "un mot de passe d'essai"
HEAD = "POST /login HTTP/1.1\r\nHost: 127.0.0.1\r\n"
# Le corps annoncé n'arrive jamais en entier
UNFINISHED = {
    "un corps court": f"{HEAD}Content-Length: 4000\r\n\r\nname=",
    "un corps au-dela de la reserve": f"{HEAD}Content-Length: 1000000\r\n\r\n" + "a" * 20000,
    "un corps en morceaux": f"{HEAD}Transfer-Encoding: chunked\r\n\r\n5\r\nname=\r\n",
    "de longs morceaux": f"{HEAD}Transfer-Encoding: chunked\r\n\r\n4e20\r\n" + "a" * 20000 + "\r\n",
}
SEATS = 120  # waitress prend 100 connexions à la fois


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


class Phone:
    def __init__(self, port):
        self.port, self.cookie = port, ""

    def ask(self, method, path, body=None):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=4)
        try:
            connection.request(method, path, body, {"Cookie": self.cookie})
            answer = connection.getresponse()
            answer.read()
            self.cookie = answer.getheader("Set-Cookie", self.cookie).split(";")[0]
            return answer.status
        except OSError:
            return None
        finally:
            connection.close()


def attack(caddy, protected, report):
    """Rend, pour chaque sorte de requête inachevée, si le téléphone connecté a encore sa réponse."""
    old = subprocess.run([caddy, "version"], capture_output=True, text=True, check=True).stdout.lstrip("v").startswith("2.6.")
    http_port, port = free_port(), free_port()
    site = re.sub(r"^alarme\.exemple\.fr", f"http://127.0.0.1:{port}", SITE, flags=re.M).replace("127.0.0.1:18831", f"127.0.0.1:{http_port}")
    site = re.sub(rf"^\s*{LINE}$", ("buffer_requests\nmax_buffer_size 8KB" if old else LINE) if protected else "", site, flags=re.M)
    with tempfile.TemporaryDirectory() as folder:
        (Path(folder) / "serveur.secrets").write_text("mot_de_passe=x\n")
        (Path(folder) / "Caddyfile").write_text("{\nadmin off\n}\n" + site)
        command = [sys.executable, "-m", "alarme", folder]
        subprocess.run([*command, "acces", "ajouter", "theo"], cwd=SERVER, input=PASSWORD, text=True, check=True, stdout=subprocess.DEVNULL)
        home = {**os.environ, "HOME": folder, "XDG_DATA_HOME": folder, "XDG_CONFIG_HOME": folder}
        with open(Path(folder) / "journal", "w") as log:
            running = [subprocess.Popen([*command, "servir", "--broker", "1", "--http", str(http_port)], cwd=SERVER, stdout=log, stderr=log),
                       subprocess.Popen([caddy, "run", "--config", f"{folder}/Caddyfile", "--adapter", "caddyfile"], env=home, stdout=log, stderr=log)]
        try:
            phone, end = Phone(port), time.monotonic() + 10
            while phone.ask("GET", "/") != 200 and time.monotonic() < end:
                time.sleep(0.2)
            if phone.ask("POST", "/login", urllib.parse.urlencode({"name": "theo", "password": PASSWORD})) != 303 or phone.ask("GET", "/state") != 200:
                report["le telephone se connecte"] = False
                print((Path(folder) / "journal").read_text()[-2000:])
                return
            for name, request in UNFINISHED.items():
                pending = [socket.create_connection(("127.0.0.1", port)) for _ in range(SEATS)]
                for connection in pending:
                    connection.sendall(request.encode())
                time.sleep(1.5)
                report[name] = phone.ask("GET", "/state") == 200
                for connection in pending:
                    connection.close()
                time.sleep(1)
        finally:
            for process in running:
                process.kill()
                process.wait()


def main():
    programs = sys.argv[1:] or ["caddy"]
    trials = [(caddy, protected, {}) for caddy in programs for protected in (True, False)]
    threads = [threading.Thread(target=attack, args=trial) for trial in trials]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()
    failures = 0
    for caddy, protected, report in trials:
        print(f"{caddy}, {'avec' if protected else 'sans'} le reglage de serveur/Caddyfile")
        for name, answered in report.items():
            print(f"  {'le telephone a sa reponse' if answered else 'PLUS DE REPONSE'} pendant {name}")
        # La contre-épreuve prouve que l'attaque atteint le serveur : sans elle, une attaque mal formée passerait pour repoussée
        good = len(report) == len(UNFINISHED) and (all(report.values()) if protected else not report["un corps court"] and not report["un corps en morceaux"])
        failures += not good
        print("  OK" if good else "  ECHEC")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
