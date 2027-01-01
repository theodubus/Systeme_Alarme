"""
Fabrique lib/HttpServer/cert.h, le certificat et la clé privée du HTTPS de l'ESP32, s'il n'existe pas encore.

Lancé avant chaque build (extra_scripts dans platformio.ini), ou à la main : python3 generate_cert.py
Le fichier contient une clé privée, propre à cet ordinateur : git l'ignore, il ne se committe jamais.
L'effacer en fait fabriquer un neuf au build suivant ; le navigateur redemande alors d'accepter le certificat.
"""

import os
import shutil
import subprocess
import sys
import tempfile

HEADER = os.path.join("lib", "HttpServer", "cert.h")
# L'adresse de l'ESP32 sur le réseau de la maison, et ses noms
SAN = "IP:192.168.1.9,DNS:esp32.local,DNS:alarme-esp32"
# Sous Windows, openssl vient avec Git, sans être dans le PATH
GIT_OPENSSL = r"C:\Program Files\Git\usr\bin\openssl.exe"


def find_openssl():
    openssl = shutil.which("openssl") or (GIT_OPENSSL if os.path.isfile(GIT_OPENSSL) else None)
    if not openssl:
        raise SystemExit("[cert] Il manque openssl, qui fabrique le certificat de l'ESP32 : paquet openssl sous Linux, "
                         "present sous macOS, installe avec Git sous Windows")
    return openssl


def _c_array(name, data):
    lines = [", ".join(f"0x{b:02x}" for b in data[i:i + 12]) for i in range(0, len(data), 12)]
    return (f"static unsigned char {name}[] = {{\n  " + ",\n  ".join(lines) + "\n};\n"
            f"static uint16_t {name}_LEN = {len(data)};\n")


def generate(path, openssl):
    """Un certificat autosigné de 10 ans et sa clé RSA, que la librairie HTTPS attend en DER."""
    def run(*args):
        r = subprocess.run([openssl, *args], capture_output=True)
        if r.returncode != 0:
            raise SystemExit(f"[cert] openssl {args[0]} a echoue : {r.stderr.decode(errors='replace').strip()}")
        return r.stdout

    with tempfile.TemporaryDirectory() as folder:
        key, cert = os.path.join(folder, "key.pem"), os.path.join(folder, "cert.pem")
        run("req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "3650", "-subj", "/CN=alarme-esp32",
            "-addext", f"subjectAltName={SAN}", "-keyout", key, "-out", cert)
        cert_der = run("x509", "-in", cert, "-outform", "DER")
        key_der = run("pkcs8", "-topk8", "-nocrypt", "-in", key, "-outform", "DER")
    text = ("// Fabriqué par generate_cert.py. Contient une clé privée : ne jamais le committer\n"
            "#ifndef CERT_H\n#define CERT_H\n\n" + _c_array("CERT_DER", cert_der) + "\n" + _c_array("KEY_DER", key_der)
            + "\n#endif\n")
    # Écrit d'un coup, lisible par son seul propriétaire : un build interrompu ne laisse pas un fichier tronqué
    fd, temporary = tempfile.mkstemp(dir=os.path.dirname(path), prefix="cert.h.")
    with os.fdopen(fd, "w", encoding="utf-8") as f:
        f.write(text)
    os.replace(temporary, path)


def ensure_cert(project):
    """Ne touche pas à un certificat déjà là : le changer ferait redemander son accord à chaque navigateur."""
    path = os.path.join(project, HEADER)
    if os.path.isfile(path):
        return False
    generate(path, find_openssl())
    print(f"[cert] {HEADER} fabrique : un certificat neuf, propre a cet ordinateur")
    return True


if "Import" in globals():  # sous PlatformIO
    Import("env")  # noqa: F821
    ensure_cert(env["PROJECT_DIR"])  # noqa: F821
elif __name__ == "__main__":
    ensure_cert(os.path.dirname(os.path.abspath(__file__)))
    sys.exit(0)
