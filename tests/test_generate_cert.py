"""Le certificat de l'ESP32, fabriqué au build au lieu d'être versionné : sa forme, celle que la librairie HTTPS lit, et sa clé jamais dans git."""
import contextlib
import io
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import generate_cert

ROOT = Path(__file__).resolve().parents[1]


def array(text, name):
    """Un tableau du fichier, dont la longueur déclarée est la vraie."""
    body, length = re.search(rf"static unsigned char {name}\[\] = {{(.*?)}};\nstatic uint16_t {name}_LEN = (\d+);", text, re.S).groups()
    data = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-f]{2})", body))
    assert len(data) == int(length), f"{name}_LEN"
    return data


@unittest.skipUnless(shutil.which("openssl"), "openssl absent de cette machine : rien à essayer sans lui")
class Certificate(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.project = Path(folder.name)
        self.header = self.project / generate_cert.HEADER
        self.header.parent.mkdir(parents=True)

    def ensure(self):
        with contextlib.redirect_stdout(io.StringIO()):
            return generate_cert.ensure_cert(str(self.project))

    def openssl(self, *args, data):
        return subprocess.run(["openssl", *args], input=data, capture_output=True, check=True).stdout

    def test_la_cle_est_celle_du_certificat(self):
        self.assertTrue(self.ensure())
        text = self.header.read_text(encoding="utf-8")
        cert, key = array(text, "CERT_DER"), array(text, "KEY_DER")
        of_cert = self.openssl("x509", "-inform", "DER", "-noout", "-pubkey", data=cert)
        of_key = self.openssl("pkey", "-inform", "DER", "-pubout", data=key)
        self.assertEqual(of_cert, of_key)
        shown = self.openssl("x509", "-inform", "DER", "-noout", "-text", data=cert).decode()
        self.assertIn("IP Address:192.168.1.9, DNS:esp32.local, DNS:alarme-esp32", shown)
        self.assertIn("(2048 bit)", shown)

    def test_un_certificat_deja_la_ne_change_pas(self):
        self.header.write_text("celui de cet ordinateur", encoding="utf-8")
        self.assertFalse(self.ensure())
        self.assertEqual(self.header.read_text(encoding="utf-8"), "celui de cet ordinateur")

    def test_chaque_ordinateur_a_sa_cle(self):
        self.ensure()
        first = array(self.header.read_text(encoding="utf-8"), "KEY_DER")
        self.header.unlink()
        self.ensure()
        self.assertNotEqual(first, array(self.header.read_text(encoding="utf-8"), "KEY_DER"))

    def test_un_echec_d_openssl_ne_laisse_rien(self):
        with self.assertRaises(SystemExit):
            generate_cert.generate(str(self.header), shutil.which("false"))
        self.assertEqual(list(self.header.parent.iterdir()), [])


class Missing(unittest.TestCase):
    def test_sans_openssl_le_build_dit_quoi_installer(self):
        with mock.patch.object(generate_cert.shutil, "which", return_value=None), \
                mock.patch.object(generate_cert.os.path, "isfile", return_value=False):
            with self.assertRaisesRegex(SystemExit, "Il manque openssl"):
                generate_cert.find_openssl()

    def test_git_ignore_la_cle(self):
        if not (ROOT / ".git").exists():
            self.skipTest("hors d'un dépôt git")
        r = subprocess.run(["git", "check-ignore", "-q", generate_cert.HEADER], cwd=ROOT)
        self.assertEqual(r.returncode, 0)
        tracked = subprocess.run(["git", "ls-files", generate_cert.HEADER], cwd=ROOT, capture_output=True, text=True).stdout
        self.assertEqual(tracked, "")
