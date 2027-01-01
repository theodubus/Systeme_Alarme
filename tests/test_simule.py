"""L'ESP32 simulé, sur le mini PC : un ESP32 déjà relié se voit, ce qu'on lui dit ne part que dans son tube, et son retrait n'emporte que ses
propres événements."""
import os
import socket
import tempfile
import time
import unittest
from pathlib import Path

from serveur.alarme.database import Database
from tools.verif.mqtt import simule

SHIM = Path(__file__).resolve().parent.parent / "tools/verif/mqtt/shim/shim.cpp"


class Retrait(unittest.TestCase):
    def test_seuls_ses_evenements_partent(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "alarme.sqlite"
            database = Database(path)
            with database.write() as db:
                for series, rank in (("0badface", 0), ("face1234", 0), ("1234face", 0), ("face1234", 1), ("face9999", 0)):
                    db.execute("INSERT INTO event (series, rank, e, t, approx) VALUES (?, ?, 'ALARM_ON', 1800000000, 0)", (series, rank))
                db.execute("INSERT INTO access VALUES ('un', 'x')")
            self.assertEqual(simule.forget(path), 3)
            self.assertEqual(database.read("SELECT series FROM event ORDER BY seq"), [("0badface",), ("1234face",)])
            self.assertEqual(database.read("SELECT name FROM access"), [("un",)])
            self.assertEqual(simule.forget(path), 0)
            database.close()

    def test_la_marque_est_celle_que_l_esp32_simule_ecrit(self):
        self.assertIn(f"return 0x{simule.MARK}0000u | x;", SHIM.read_text(encoding="utf-8"))


@unittest.skipUnless(Path("/proc/net/tcp").is_file(), "Linux seul range ses connexions dans /proc/net")
class Relie(unittest.TestCase):
    def test_seule_une_connexion_ouverte_compte(self):
        families = [(socket.AF_INET, "127.0.0.1")] + [(socket.AF_INET6, "::1")] * Path("/proc/net/tcp6").is_file()
        for family, address in families:
            with self.subTest(address), tempfile.TemporaryDirectory() as folder, socket.create_server((address, 0), family=family) as listener:
                port = listener.getsockname()[1]
                Path(folder, "mosquitto.conf").write_text(f"listener {port}\ntls_version tlsv1.2\nlistener 1 127.0.0.1\n")
                self.assertFalse(simule.linked(Path(folder)))
                with socket.create_connection((address, port)):
                    kept, _ = listener.accept()
                    self.assertTrue(simule.linked(Path(folder)))
                kept.close()
                end = time.monotonic() + 3
                while simule.linked(Path(folder)) and time.monotonic() < end:
                    time.sleep(0.05)
                self.assertFalse(simule.linked(Path(folder)))


class Tube(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.pipe, self.other = Path(folder.name) / "commandes", Path(folder.name) / "autre"

    def test_ecrit_dans_un_tube_qu_on_lit(self):
        os.mkfifo(self.pipe)
        reader = os.open(self.pipe, os.O_RDONLY | os.O_NONBLOCK)
        self.addCleanup(os.close, reader)
        simule.tell(self.pipe, "pir 1\n", os.O_NONBLOCK)
        self.assertEqual(os.read(reader, 100), b"pir 1\n")

    def test_refuse_un_lien_un_fichier_et_un_tube_sans_lecteur(self):
        self.other.write_text("intact")
        self.pipe.symlink_to(self.other)
        self.assertRaises(OSError, simule.tell, self.pipe, "pir 1\n", os.O_NONBLOCK)
        self.pipe.unlink()
        self.pipe.write_text("intact")
        self.assertRaises(OSError, simule.tell, self.pipe, "pir 1\n", os.O_NONBLOCK)
        self.assertEqual((self.other.read_text(), self.pipe.read_text()), ("intact", "intact"))
        self.pipe.unlink()
        os.mkfifo(self.pipe)
        self.assertRaises(OSError, simule.tell, self.pipe, "pir 1\n", os.O_NONBLOCK)


if __name__ == "__main__":
    unittest.main()
