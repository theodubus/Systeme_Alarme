"""La règle qui ouvre à Mosquitto le dossier de l'alarme, là où AppArmor l'enferme (T-0035) : sur de faux dossiers d'AppArmor. Ce qu'elle permet,
seule une vraie machine le montre : tools/verif/mqtt/essai.py, dans la copie publique."""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parent.parent / "serveur/mosquitto/apparmor.sh"
OTHER = "/srv/autre-broker/** r,\n"


class Regle(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.profiles, self.reloaded = self.root / "apparmor.d", self.root / "recharge"
        self.profiles.mkdir()
        self.rules = self.profiles / "local/mosquitto"
        for name, body in (("aa-enabled", "exit 0"), ("apparmor_parser", f'echo "$@" >> {self.reloaded}')):
            tool = self.root / "bin" / name
            tool.parent.mkdir(exist_ok=True)
            tool.write_text(f"#!/bin/sh\n{body}\n")
            tool.chmod(0o755)

    def run_script(self, *arguments):
        return subprocess.run([SCRIPT, *arguments], capture_output=True, text=True, env={**os.environ, "PATH": f"{self.root}/bin:{os.environ['PATH']}"})

    def profile(self):
        (self.profiles / "mosquitto").write_text("profile mosquitto /usr/sbin/mosquitto {\n}\n")

    def test_sans_le_profil_rien_ne_change(self):
        for action in ("ouvre", "ferme"):
            self.assertEqual(self.run_script(action, self.profiles).returncode, 0)
        self.assertEqual(list(self.profiles.iterdir()), [])
        self.assertFalse(self.reloaded.exists())

    def test_ouverte_deux_fois_la_regle_n_y_est_qu_une(self):
        self.profile()
        for _ in range(2):
            self.assertEqual(self.run_script("ouvre", self.profiles).returncode, 0)
        self.assertEqual(self.rules.read_text().splitlines(), ["/var/lib/alarme-broker/** r,  # alarme", "/var/lib/alarme-broker/donnees/** rwk,  # alarme"])
        self.assertEqual(self.reloaded.read_text().splitlines(), [f"-r -T -W {self.profiles}/mosquitto"] * 2)

    def test_retiree_elle_laisse_les_regles_des_autres(self):
        self.profile()
        self.rules.parent.mkdir()
        self.rules.write_text(OTHER.rstrip())  # sans fin de ligne
        self.run_script("ouvre", self.profiles)
        self.assertEqual(self.rules.read_text().splitlines(True)[0], OTHER)
        self.assertEqual(self.run_script("ferme", self.profiles).returncode, 0)
        self.assertEqual(self.rules.read_text(), OTHER)

    def test_retiree_seule_elle_ne_laisse_pas_de_fichier(self):
        self.profile()
        self.run_script("ouvre", self.profiles)
        self.reloaded.unlink()
        self.run_script("ferme", self.profiles)
        self.assertFalse(self.rules.exists())
        # La copie compilée que garde le système est refaite : il ne voit pas qu'un fichier a disparu, et appliquerait encore la règle
        self.assertEqual(self.reloaded.read_text(), f"-r -T -W {self.profiles}/mosquitto\n")

    def test_sans_dire_quoi_faire_il_s_arrete(self):
        self.profile()
        self.assertEqual(self.run_script().returncode, 1)
        self.assertFalse(self.rules.exists())


if __name__ == "__main__":
    unittest.main()
