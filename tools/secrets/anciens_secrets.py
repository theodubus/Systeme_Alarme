"""Cherche dans des dossiers les secrets de l'historique de ce dépôt, sans jamais les afficher ; sort en échec s'il en trouve.

  anciens_secrets.py <clone de ce dépôt, avec tout son historique> <dossier…>

Contre-épreuve : chaque secret doit d'abord se retrouver dans le fichier d'où il vient, sinon la recherche ne prouve rien.
"""
import base64
import re
import subprocess
import sys
from pathlib import Path

SOURCES = ("lib/WiFiServer/WiFiConfig.h", "lib/WiFiServer/WiFiServer.h", "lib/HttpServer/HttpConfig.h", "lib/HttpServer/cert.h", "src/main.cpp")


def _octets(texte):
    return bytes(int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{2})\b", texte))


def _git(depot, *args):
    return subprocess.run(["git", *args], cwd=depot, capture_output=True).stdout.decode("utf-8", "replace")


def contient(contenu, secret):
    """Un mot de passe tel quel ; une clé en tableau C, quels que soient ses retours à la ligne, en brut, en hexadécimal ou en base64."""
    if isinstance(secret, str):
        return secret.encode() in contenu
    milieu = secret[300:360]
    serre = re.sub(rb"\s", b"", contenu)
    return (milieu in contenu or milieu.hex().encode() in serre.lower() or base64.b64encode(secret)[400:480] in serre
            or milieu in _octets(contenu.decode("latin-1")))


def secrets_de_l_historique(depot):
    """{secret : (son nom, le contenu d'où il vient)}"""
    trouves = {}
    for f in SOURCES:
        for sha in _git(depot, "log", "--all", "--format=%H", "--", f).split():
            texte = _git(depot, "show", f"{sha}:{f}")
            for nom, valeur in re.findall(r'(?i)\b(\w*(?:SSID|PASSWORD|PASS))\s*=?\s*"([^"\n]{3,})"', texte):
                trouves.setdefault(valeur, (f"{nom} de {f}", texte.encode()))
            cle = re.search(r"KEY_DER\[\] = \{(.*?)\}", texte, re.S)
            if cle:
                trouves.setdefault(_octets(cle[1]), (f"la clé de {f}", texte.encode()))
    return trouves


def main():
    depot, *dossiers = sys.argv[1:]
    secrets = secrets_de_l_historique(depot)
    if not secrets or not all(contient(origine, s) for s, (_, origine) in secrets.items()):
        sys.exit("contre-épreuve ratée : la recherche ne retrouve pas un secret là où il est")
    fuites = [f"{nom} : {p}" for d in dossiers for p in sorted(Path(d).rglob("*")) if p.is_file() and ".git" not in p.parts
              for s, (nom, _) in secrets.items() if contient(p.read_bytes(), s)]
    print(f"{len(secrets)} secrets de l'historique, chacun retrouvé dans son fichier d'origine")
    sys.exit("\n".join(["TROUVÉ :", *fuites]) if fuites else print("aucun dans", *dossiers))


if __name__ == "__main__":
    main()
