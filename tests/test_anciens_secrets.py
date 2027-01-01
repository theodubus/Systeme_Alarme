"""La recherche des anciens secrets : elle retrouve une clé sous chaque forme, et un mot de passe effacé depuis."""
import subprocess
import tempfile
import unittest
from pathlib import Path

from tools.secrets import anciens_secrets


class OldSecrets(unittest.TestCase):
    KEY = bytes(i * 7 % 256 for i in range(1200))

    def test_une_cle_se_retrouve_sous_chaque_forme(self):
        import base64
        array = ",\n  ".join(", ".join(f"0x{b:02x}" for b in self.KEY[i:i + 12]) for i in range(0, 1200, 12))
        for form in (array.encode(), self.KEY, self.KEY.hex().encode(), base64.encodebytes(self.KEY)):
            self.assertTrue(anciens_secrets.contient(b"avant " + form + b" apres", self.KEY))
        self.assertFalse(anciens_secrets.contient(b"rien ici", self.KEY))

    def test_un_mot_de_passe_efface_depuis_se_retrouve(self):
        with tempfile.TemporaryDirectory() as folder:
            f = Path(folder) / "lib/WiFiServer/WiFiConfig.h"
            f.parent.mkdir(parents=True)
            git = ["git", "-c", "user.name=x", "-c", "user.email=x@example.invalid", "-c", "core.hooksPath="]
            subprocess.run([*git, "init", "-q"], cwd=folder, check=True)
            for text in ('#define WIFI_PASSWORD "un ancien secret"', '// plus rien'):
                f.write_text(text, encoding="utf-8")
                subprocess.run([*git, "add", "-A"], cwd=folder, check=True)
                subprocess.run([*git, "commit", "-qm", "x"], cwd=folder, check=True)
            self.assertEqual(list(anciens_secrets.secrets_de_l_historique(folder)), ["un ancien secret"])
