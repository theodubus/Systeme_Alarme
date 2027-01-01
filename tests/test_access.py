"""Les accès, les sessions et le freinage (T-0013, ADR-0010), sans réseau."""
import contextlib
import io
import sys
import tempfile
import threading
import unittest
from pathlib import Path
from unittest import mock

from serveur.alarme import access as module
from serveur.alarme.__main__ import main
from serveur.alarme.access import SESSION_S, Access, Throttle
from serveur.alarme.database import Database

NOW = 1_800_000_000
DAY = 86400
PASSWORD = "correct horse battery"


class Case(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        # Le vrai coût de scrypt se mesure dans un test à part ; ici, il ne prouve rien et prendrait des minutes
        cheap = mock.patch.dict(module.SCRYPT, n=2)
        cheap.start()
        self.addCleanup(cheap.stop)
        self.database, self.access = self.open()

    def open(self):
        database = Database(self.folder / "alarme.sqlite")
        self.addCleanup(database.close)
        return database, Access(database)


class Accesses(Case):
    def test_les_acces_sont_une_liste(self):
        self.assertFalse(self.access.put("Theo", PASSWORD))
        self.assertFalse(self.access.put("camille", "un autre mot de passe"))
        self.assertEqual(self.access.names(), ["camille", "theo"])
        self.assertTrue(self.access.login("theo", PASSWORD, NOW))
        self.assertTrue(self.access.login("camille", "un autre mot de passe", NOW))
        self.assertIsNone(self.access.login("camille", PASSWORD, NOW))
        self.assertIsNone(self.access.login("personne", PASSWORD, NOW))

    def test_le_meme_nom_quel_que_soit_le_clavier(self):
        self.access.put("Théo", "mot de passe à é")
        self.assertTrue(self.access.login(" the\u0301O ", "mot de passe a\u0300 e\u0301", NOW))

    def test_nom_ou_mot_de_passe_qui_ne_vont_pas(self):
        for name, password in (("", PASSWORD), ("a" * 41, PASSWORD), ("a\nb", PASSWORD), ("a", "onze lettre"), ("a", "x" * 201)):
            with self.assertRaises(ValueError):
                self.access.put(name, password)
        self.assertEqual(self.access.names(), [])
        self.access.put("a", "x" * 200)
        self.assertIsNone(self.access.login("a", "x" * 5000, NOW))

    def test_rien_ne_se_garde_en_clair(self):
        self.access.put("theo", PASSWORD)
        token = self.access.login("theo", PASSWORD, NOW)
        self.database.close()
        content = b"".join(p.read_bytes() for p in self.folder.iterdir())
        self.assertIn(b"theo", content)
        self.assertNotIn(PASSWORD.encode(), content)
        self.assertNotIn(token.encode(), content)


class Cost(unittest.TestCase):
    def test_un_essai_coute_32_mo(self):
        self.assertGreaterEqual(128 * module.SCRYPT["n"] * module.SCRYPT["r"], 32 * 2**20)
        self.assertGreaterEqual(module.SCRYPT["p"], 3)


class Sessions(Case):
    def setUp(self):
        super().setUp()
        self.access.put("theo", PASSWORD)
        self.access.put("camille", PASSWORD)
        self.token = self.access.login("theo", PASSWORD, NOW)
        self.other = self.access.login("camille", PASSWORD, NOW)

    def test_survit_a_un_redemarrage(self):
        self.database.close()
        _, access = self.open()
        self.assertEqual(access.session(self.token, NOW + 60), ("theo", False))

    def test_un_jeton_invente_ne_vaut_rien(self):
        for token in ("", "x", self.token[:-1], self.token + "x", "é"):
            self.assertIsNone(self.access.session(token, NOW))

    def test_dure_180_jours_apres_le_dernier_usage(self):
        self.assertEqual(self.access.session(self.token, NOW + SESSION_S), ("theo", True))
        self.assertEqual(self.access.session(self.token, NOW + 2 * SESSION_S), ("theo", True))
        self.assertIsNone(self.access.session(self.other, NOW + SESSION_S + 1))
        self.assertIsNone(self.access.session(self.token, NOW + 3 * SESSION_S + 1))

    def test_prolongee_une_fois_par_jour(self):
        self.assertEqual(self.access.session(self.token, NOW + DAY + 1), ("theo", True))
        self.assertEqual(self.access.session(self.token, NOW + DAY + 2), ("theo", False))

    def test_tombe_quand_son_mot_de_passe_change_ou_que_son_acces_est_retire(self):
        _, command = self.open()  # la commande, un autre programme que le serveur
        self.assertTrue(command.put("Theo", PASSWORD))
        self.assertIsNone(self.access.session(self.token, NOW))
        self.assertEqual(self.access.session(self.other, NOW), ("camille", False))
        self.assertTrue(command.remove("Camille"))
        self.assertIsNone(self.access.session(self.other, NOW))
        self.assertIsNone(self.access.login("camille", PASSWORD, NOW))
        self.assertFalse(command.remove("camille"))

    def test_un_mot_de_passe_change_pendant_la_verification_ne_connecte_pas(self):
        real = module._hash

        def slow(password, salt):
            result = real(password, salt)
            with mock.patch.object(module, "_hash", real):
                self.access.put("theo", "un nouveau mot de passe")
            return result
        with mock.patch.object(module, "_hash", slow):
            self.assertIsNone(self.access.login("theo", PASSWORD, NOW))

    def test_disque_plein_une_session_ouverte_marche_encore(self):
        self.database.read("PRAGMA query_only = ON")
        self.assertEqual(self.access.session(self.token, NOW + 2 * DAY), ("theo", False))


class Throttling(unittest.TestCase):
    def test_cinq_essais_par_adresse_puis_un_par_minute(self):
        throttle = Throttle()
        self.assertEqual([throttle.take("1.2.3.4", NOW) for _ in range(5)], [0] * 5)
        self.assertEqual(throttle.take("1.2.3.4", NOW), 60)
        self.assertEqual(throttle.take("1.2.3.4", NOW + 59), 1)
        self.assertEqual(throttle.take("1.2.3.5", NOW), 0)
        self.assertEqual(throttle.take("1.2.3.4", NOW + 60), 0)
        self.assertEqual(throttle.take("1.2.3.4", NOW + 60), 60)
        self.assertEqual([throttle.take("1.2.3.4", NOW + 3600) for _ in range(6)], [0] * 5 + [60])

    def test_soixante_en_tout_puis_un_toutes_les_dix_secondes(self):
        throttle = Throttle()
        self.assertEqual({throttle.take(f"10.0.0.{i}", NOW) for i in range(60)}, {0})
        self.assertEqual(throttle.take("10.0.1.1", NOW), 10)
        self.assertEqual(throttle.take("10.0.1.1", NOW + 10), 0)
        self.assertEqual(throttle.take("10.0.1.2", NOW + 10), 10)

    def test_un_refus_ne_coute_rien(self):
        throttle = Throttle()
        for _ in range(500):
            throttle.take("1.2.3.4", NOW)
        self.assertEqual({throttle.take(f"10.0.0.{i}", NOW) for i in range(55)}, {0})
        self.assertGreater(throttle.take("10.0.1.1", NOW), 0)

    def test_un_bon_mot_de_passe_rend_l_essai(self):
        throttle = Throttle()
        for _ in range(100):
            self.assertEqual(throttle.take("1.2.3.4", NOW), 0)
            throttle.give_back("1.2.3.4", NOW)

    def test_un_abonne_ipv6_a_tout_un_reseau_d_adresses(self):
        throttle = Throttle()
        self.assertEqual([throttle.take(f"2001:db8:1:2::{i}", NOW) for i in range(6)], [0] * 5 + [60])
        self.assertEqual(throttle.take("2001:db8:1:3::1", NOW), 0)

    def test_des_essais_simultanes_n_y_echappent_pas(self):
        throttle, results = Throttle(), []
        threads = [threading.Thread(target=lambda: results.append(throttle.take("1.2.3.4", NOW))) for _ in range(40)]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        self.assertEqual(results.count(0), 5)

    def test_les_adresses_s_oublient(self):
        throttle = Throttle()
        for i in range(1000):
            self.assertEqual(throttle.take(f"10.0.{i // 250}.{i % 250}", NOW + 10 * i), 0)
        self.assertLess(len(throttle._used), 10)


class Command(Case):
    def run_command(self, *arguments, stdin=""):
        out = io.StringIO()
        with mock.patch.object(sys, "stdin", io.StringIO(stdin)), contextlib.redirect_stdout(out):
            main([str(self.folder), "acces", *arguments])
        return out.getvalue().strip()

    def test_ajouter_changer_retirer(self):
        self.assertIn("Aucun accès", self.run_command("liste"))
        self.assertEqual(self.run_command("ajouter", "Theo", stdin=PASSWORD + "\n"), "Ajouté.")
        token = self.access.login("theo", PASSWORD, NOW)
        self.assertEqual(self.run_command("liste"), "theo")
        self.assertIn("changé", self.run_command("ajouter", "theo", stdin="un nouveau mot de passe\n"))
        self.assertIsNone(self.access.session(token, NOW))
        self.assertIn("Retiré", self.run_command("retirer", "theo"))
        self.assertEqual(self.access.names(), [])

    def test_une_erreur_se_dit_et_ne_change_rien(self):
        for arguments, stdin in ((("ajouter", "theo"), "court\n"), (("ajouter",), ""), (("retirer", "theo"), "")):
            with self.assertRaises(SystemExit) as stopped:
                self.run_command(*arguments, stdin=stdin)
            self.assertIsInstance(stopped.exception.code, str)
        self.assertEqual(self.access.names(), [])


if __name__ == "__main__":
    unittest.main()
