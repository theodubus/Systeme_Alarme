"""Les ports des essais de tools/verif : aucun ne peut être pris par une connexion sortante avant que son serveur l'ouvre."""
import shutil
import unittest
from pathlib import Path

from tools.verif.mqtt import essai as mqtt
from tools.verif.proxy import essai as proxy

LENT = Path("/proc/sys/net/ipv4/ip_local_port_range")  # ceux que Linux prête


def tearDownModule():
    shutil.rmtree(mqtt.TMP, ignore_errors=True)  # créé dès que le module se charge


@unittest.skipUnless(LENT.is_file(), "ces essais ne tournent que sous Linux, qui dit ici quels ports il prête")
class Ports(unittest.TestCase):
    def test_aucun_port_prete_par_le_systeme_ni_rendu_deux_fois(self):
        low, high = map(int, LENT.read_text().split())
        for trial in (mqtt, proxy):
            with self.subTest(trial.__name__):
                ports = [trial.free_port() for _ in range(200)]
                self.assertEqual([p for p in ports if low <= p <= high], [])
                self.assertEqual(len(set(ports)), len(ports))


if __name__ == "__main__":
    unittest.main()
