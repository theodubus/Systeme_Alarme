"""Ce que le serveur garde de l'alarme (T-0021, ADR-0010) : événements une seule fois, dates, état et présence."""
import json
import logging
import sqlite3
import tempfile
import unittest
from pathlib import Path

from serveur.alarme.alarm import Alarm
from serveur.alarme.database import Database

NOW = 1_800_000_000


def event(rank, e="ALARM_ON", t=NOW, series="0000abcd", **more):
    return json.dumps({"id": f"{series}-{rank}", "e": e, "t": t, **more}).encode()


def state(code="CALM", t=NOW, countdown=0, challenge="00ff"):
    return json.dumps({"state": code, "countdown": countdown, "entryDelay": 30, "exitDelay": 20, "t": t, "challenge": challenge}).encode()


class Case(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = Path(folder.name) / "alarme.sqlite"
        self.start()
        logging.getLogger("alarme").setLevel(logging.CRITICAL)
        self.addCleanup(logging.getLogger("alarme").setLevel, logging.NOTSET)

    def start(self):
        """Le serveur démarre, sur la base que le précédent a laissée."""
        self.database = Database(self.path)
        self.addCleanup(self.database.close)
        self.alarm = Alarm(self.database)

    def says(self, topic, payload, now=NOW, retained=False):
        self.alarm.receive(f"alarme/{topic}", payload, retained, now)

    def names(self):
        return [e["e"] for e in self.alarm.history()]


class Events(Case):
    def test_un_evenement_renvoye_n_est_garde_qu_une_fois(self):
        self.says("event", event(0))
        self.says("event", event(1, "MOTION_START", t=None, age=5))
        before = self.alarm.history()
        self.says("event", event(0))
        self.start()  # renvoyé après un redémarrage du serveur aussi
        self.says("event", event(0))
        self.says("event", event(1, "MOTION_START", t=None, age=41), now=NOW + 60)  # renvoyé plus tard : son âge a changé
        self.assertEqual(self.alarm.history(), before)
        self.assertEqual(self.names(), ["MOTION_START", "ALARM_ON"])

    def test_meme_rang_d_une_autre_serie_est_un_autre_evenement(self):
        self.says("event", event(0))
        self.says("event", event(0, "BOOT_POWER", t=NOW + 1, series="0000ffff"))
        self.assertEqual(self.names(), ["ALARM_ON", "BOOT_POWER"])

    def test_un_trou_dans_les_rangs_se_retrouve(self):
        for rank in (0, 1, 4):
            self.says("event", event(rank, t=NOW + rank))
        self.assertEqual([e.get("lost") for e in self.alarm.history()], [None, None, 2])
        # Une nouvelle série repart de zéro : son début manquant est une perte aussi
        self.says("event", event(3, t=NOW + 10, series="0000ffff"))
        self.assertEqual([e.get("lost") for e in self.alarm.history()], [None, None, 2, 3])
        # La perte se voit même quand la période ne montre pas ce qui la précède
        self.assertEqual(self.alarm.history(since=NOW + 4, until=NOW + 5), [{"e": "ALARM_ON", "t": NOW + 4, "lost": 2}])
        self.says("event", event(2, t=NOW + 2))  # arrivé en retard, il comble une partie du trou
        self.assertEqual([e.get("lost") for e in self.alarm.history()], [None, None, None, 1, 3])

    def test_ce_qui_precede_la_mise_en_service_n_est_pas_une_perte(self):
        self.says("event", event(17))
        self.says("event", event(18, t=NOW + 1))
        self.assertEqual([e.get("lost") for e in self.alarm.history()], [None, None])

    def test_sans_date_celle_du_mini_pc_moins_l_age_dite_approximative(self):
        self.says("event", event(0, "MOTION_START", t=None, age=100), now=NOW + 0.7)
        self.says("event", event(1, "ALERT_START", t=NOW - 70))
        self.assertEqual(self.alarm.history(), [{"e": "MOTION_START", "t": NOW - 100, "approx": True}, {"e": "ALERT_START", "t": NOW - 70}])

    def test_l_historique_se_demande_par_periode_dans_l_ordre(self):
        for rank, t in enumerate((NOW, NOW - 50, NOW + 50)):
            self.says("event", event(rank, t=t))
        self.assertEqual([e["t"] for e in self.alarm.history()], [NOW - 50, NOW, NOW + 50])
        self.assertEqual([e["t"] for e in self.alarm.history(since=NOW)], [NOW, NOW + 50])
        self.assertEqual([e["t"] for e in self.alarm.history(until=NOW)], [NOW - 50, NOW])

    def test_ce_qui_precede_une_periode_dit_si_l_alarme_etait_armee(self):
        self.assertIsNone(self.alarm.before(NOW))
        for rank, (e, t) in enumerate((("BOOT_POWER", NOW - 90), ("ALARM_ON", NOW - 80), ("BOOT_CRASH", NOW - 70), ("MOTION_START", NOW - 60),
                                       ("MOTION_STOP", NOW - 50), ("ALARM_OFF", NOW - 50))):
            self.says("event", event(rank, e, t=t))
        self.assertIsNone(self.alarm.before(NOW - 80))  # le redémarrage ne dit pas dans quel état
        self.assertEqual(self.alarm.before(NOW - 60), {"e": "ALARM_ON", "t": NOW - 80})  # toujours armée après le plantage
        self.assertEqual(self.alarm.before(NOW - 55)["e"], "MOTION_START")
        self.assertEqual(self.alarm.before(NOW)["e"], "ALARM_OFF")  # à la même seconde, le dernier arrivé

    def test_un_message_illisible_est_jete_sans_rien_casser(self):
        good = json.loads(event(0))
        bad = [b"", b"\xff", b"[]", b"null", b"[" * 2000, b"{}", *(json.dumps({**good, **change}).encode() for change in (
            {"id": "0000abcd"}, {"id": "0000abcd-99999999999"}, {"id": 3}, {"id": "0000abcd-0\n"}, {"e": "<script>"}, {"e": None},
            {"t": "hier"}, {"t": 12}, {"t": True}, {"t": 1.5}, {"t": None}, {"t": None, "age": -1}, {"t": 10**30}))]
        for payload in bad:
            for topic in ("event", "state", "presence"):
                self.says(topic, payload)
        self.assertEqual(self.alarm.history(), [])
        self.assertEqual(self.alarm.state(NOW)["link"], "unknown")

    def test_une_base_qui_refuse_le_dit_a_qui_doit_accuser(self):
        self.database.close()
        with self.assertRaises(sqlite3.Error):
            self.says("event", event(0))

    def test_une_ecriture_interrompue_n_ecrit_rien(self):
        with self.assertRaises(RuntimeError), self.database.write() as db:
            db.execute("INSERT INTO access VALUES ('a', 'b')")
            raise RuntimeError
        self.assertEqual(self.database.read("SELECT * FROM access"), [])


class State(Case):
    def test_l_etat_garde_les_noms_de_l_esp32(self):
        self.says("presence", b"online")
        self.says("state", state("MOTION", countdown=12))
        self.says("event", event(0))
        self.assertEqual(self.alarm.state(NOW + 5), {"state": "MOTION", "countdown": 7, "entryDelay": 30, "exitDelay": 20, "t": NOW,
                                                     "challenge": "00ff", "link": "online", "heard": NOW, "last": 1})
        self.assertEqual(self.alarm.state(NOW + 50)["countdown"], 0)

    def test_absent(self):
        self.says("state", state())
        self.says("presence", b"offline")
        self.assertEqual((self.alarm.state(NOW)["link"], self.alarm.state(NOW)["state"]), ("offline", "CALM"))
        self.says("presence", b"online")
        self.assertEqual(self.alarm.state(NOW)["link"], "online")

    def test_muet_depuis_plus_d_une_minute(self):
        self.says("presence", b"online")
        self.says("state", state())
        self.assertEqual(self.alarm.state(NOW + 60)["link"], "online")
        self.assertEqual(self.alarm.state(NOW + 61)["link"], "silent")
        self.says("state", state(), now=NOW + 62)
        self.assertEqual(self.alarm.state(NOW + 63)["link"], "online")

    def test_un_etat_garde_par_le_broker_n_est_pas_une_nouvelle(self):
        """Le serveur redémarre : le broker redonne le dernier état, qui peut dater."""
        self.says("presence", b"online", retained=True)
        self.says("state", state(t=NOW - 300), retained=True)
        self.assertEqual((self.alarm.state(NOW)["link"], self.alarm.state(NOW)["heard"]), ("silent", NOW - 300))
        self.says("state", state(t=NOW - 10), retained=True)
        self.assertEqual(self.alarm.state(NOW)["link"], "online")

    def test_garde_sans_date_on_ne_sait_pas_de_quand_il_date(self):
        self.says("state", state("MOTION", t=None, countdown=9), retained=True)
        self.assertEqual({k: self.alarm.state(NOW)[k] for k in ("link", "heard", "countdown")}, {"link": "silent", "heard": None, "countdown": 0})

    def test_une_horloge_en_avance_ne_cache_pas_un_silence(self):
        self.says("state", state(t=NOW + 9999), retained=True)
        self.assertEqual(self.alarm.state(NOW + 61)["link"], "silent")

    def test_rien_recu(self):
        self.assertEqual(self.alarm.state(NOW), {"link": "unknown", "heard": None, "last": 0})


if __name__ == "__main__":
    unittest.main()
