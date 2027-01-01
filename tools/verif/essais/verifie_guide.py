#!/usr/bin/env python3
"""docs/ESSAIS.md ne cite que des messages, des textes de la page et des réglages présents dans le code (T-0016).

Chaque ligne d'un bloc `console` et chaque passage entre accents graves doit être l'un de ceux-ci, sinon échec :
- un message de l'ESP32 ou un texte de la page : ses morceaux fixes sont des chaînes du code, `…` ou un nombre à la
  place des valeurs ;
- un extrait du code tel quel (`PIR_WARMUP_MS = 60000`), ou un fichier du dépôt ;
- une citation d'EXTERNES, ci-dessous, qui ne vient pas du code du projet et dont la source a été lue.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
CODE = [p for d in ("src", "lib", "serveur") for p in sorted((ROOT / d).rglob("*"))
        if p.suffix in (".cpp", ".h", ".example", ".py", ".sh") and not (p.parent / (p.name + ".example")).exists()]
SOURCE = {p: p.read_text(encoding="utf-8") for p in CODE}
LINK = SOURCE[ROOT / "lib/ServerLink/ServerLink.h"]
PRESENCE = re.search(r'TOPIC_PRESENCE\s+"(.+?)"', LINK)[1] + " (" + "|".join(re.findall(r'PRESENCE_O\w+\s+"(\w+)"', LINK)) + ")"
ENVS = "|".join(re.findall(r"^\[env:(\w+)\]", (ROOT / "platformio.ini").read_text(encoding="utf-8"), re.M))

EXTERNES = [
    # ESP-IDF 4.4.7, components/esp_system/task_wdt.c et panic.c ; nom de la tâche : main.cpp d'arduino-esp32 2.0.17
    r"E \(…\) task_wdt: Task watchdog got triggered\. The following tasks did not reset the watchdog in time:",
    r"E \(…\) task_wdt:  - loopTask \(CPU 1\)",
    r"Rebooting\.\.\.",
    # PlatformIO 6.2.0 (run/cli.py, device/monitor/terminal.py), plateforme espressif32 6.13.0 (builder/main.py), esptool
    rf"pio run -e ({ENVS})( -t (upload|monitor|erase))+", rf"pio device monitor -e ({ENVS})", r"pio",
    r"\[SUCCESS\]", r"Reconnecting to", r"Connecting\.\.\.", r"pip install platformio", r"logs/",
    # Terminal de l'ordinateur, adresses et mots de ce guide
    r"git (pull|clone https://github\.com/theodubus/Alarme|rev-parse --short HEAD)", r"nc -v <IP> 443", r"main",
    r"\$c = New-Object Net\.Sockets\.TcpClient\('<IP>', 443\)", r"\$c\.Close\(\)",
    # Mosquitto 2 et les outils de serveur/, essayés par tools/verif/mqtt/essai.py ; commandes de Linux et de macOS
    r"serveur/mosquitto/prepare\.sh ~/alarme-broker <IP serveur>", r"serveur/ordre\.py ~/alarme-broker( ARM| DISARM)?",
    r"~/alarme-broker(/MqttConfig\.h|/cle-des-ordres)?", PRESENCE, r"sudo", r"ip -4 addr",
    r"sudo apt install mosquitto mosquitto-clients openssl", r"brew install mosquitto", r"ipconfig getifaddr en0", r"<IP serveur>",
    r"<IP>", r"https://<IP>", r"https://<adresse publique>:<port externe>", r"\.example", r"console",
]


def pieces():
    """Les morceaux fixes des chaînes du code, coupées aux valeurs (%s, %u), aux retours à la ligne et aux balises."""
    found = set()
    for path, text in SOURCE.items():
        strings = re.findall(r'"((?:[^"\\\n]|\\.)*)"', text)
        if path.suffix == ".sh":
            strings = text.splitlines()
        if path.name == "page.h":
            strings = re.findall(r"'((?:[^'\\\n]|\\.)*)'", text) + re.findall(r">([^<>{}\n]+)<", text)
        for s in strings:
            s = re.sub(r"\\u([0-9a-f]{4})", lambda m: chr(int(m[1], 16)), s)
            found.update(re.split(r"%[-0-9.]*l*[a-z]|\\n|<[^>]*>", s))
    return {p for p in found if p.strip() and not re.fullmatch(r"\w", p)}


MESSAGE = re.compile("(?:" + "|".join(sorted(map(re.escape, pieces()), key=len, reverse=True)) + r"|\d+|…)+")
VERBATIM = re.sub(r"\s+", " ", "\n".join(SOURCE.values()))


def known(quote):
    return bool(MESSAGE.fullmatch(quote) or MESSAGE.fullmatch(quote + " ") or any(re.fullmatch(e, quote) for e in EXTERNES)
                or (len(quote) > 5 and re.search(r"(?<!\w)" + re.escape(quote) + r"(?!\w)", VERBATIM))
                or ("/" in quote and ((ROOT / quote).is_dir() or any((ROOT / (quote + s)).is_file() for s in ("", ".example")))))


def quotes(guide):
    for lang, block in re.findall(r"^ *```(\w+)\n(.*?)^ *```$", guide, re.M | re.S):
        if lang in ("console", "sh"):
            yield from (line.strip() for line in block.splitlines() if line.strip())
    prose = re.sub(r"^ *```\w+\n.*?^ *```$", "", guide, flags=re.M | re.S)
    yield from (re.sub(r"\s+", " ", q) for q in re.findall(r"`([^`]+)`", prose))


def main():
    found = list(quotes((ROOT / "docs/ESSAIS.md").read_text(encoding="utf-8")))
    unknown = sorted({q for q in found if not known(q)})
    for q in unknown:
        print(f"ECHEC absent du code : {q}")
    # Contre-épreuve : des citations fausses, proches des vraies, doivent être refusées
    false = ["Systeme armee - 30 s pour sortir", "PIR_WARMUP_MS = 6000", "PIR_WARMUP_MS = 90000", "Arme — Tranquille",
             "PIR prete", "pio run -e essai -t upload", "docs/ESSAI.md", "[WiFi] Reconnecte ! IP: …",
             "[Liaison] Connecte au serveur", "alarme/presence absent", "serveur/ordre.py ~/alarme-broker DESARME"]
    accepted = [q for q in false if known(q)]
    for q in accepted:
        print(f"ECHEC une citation fausse passe : {q}")
    if len(found) < 50:
        print(f"ECHEC {len(found)} citations seulement : le guide n'est plus lu comme prévu")
    print(f"{len(found)} citations du guide, {len(unknown)} absente(s) du code")
    return 1 if unknown or accepted or len(found) < 50 else 0


if __name__ == "__main__":
    sys.exit(main())
