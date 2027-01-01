"""Un ordre et sa réponse (T-0023, ADR-0008) : chacun la sienne, sans réseau."""
import json
import logging
import threading
import time
import unittest

from serveur.alarme.orders import MAX_ORDER, ORDER, Orders, Unreachable

SIGNATURES = "ab" * 32, "cd" * 32
FIRST, SECOND = (f"DISARM {'0f' * 16} {signature}" for signature in SIGNATURES)


def reply(result, signature=SIGNATURES[0]):
    return json.dumps({"signature": signature, "result": result}).encode()


class Replies(unittest.TestCase):
    def setUp(self):
        logging.getLogger("alarme").setLevel(logging.CRITICAL)
        self.addCleanup(logging.getLogger("alarme").setLevel, logging.NOTSET)

    def given(self, *payloads, retained=False):
        """Ce que rend un ordre quand ces réponses-là arrivent."""
        orders = Orders(lambda order: [orders.reply(p, retained) for p in payloads] or True, seconds=0.05)
        return orders.give(FIRST)

    def test_la_reponse_est_celle_de_cet_ordre(self):
        self.assertEqual(self.given(reply("STALE", SIGNATURES[1]), reply("OK")), "OK")
        self.assertIsNone(self.given(reply("OK", SIGNATURES[1])))

    def test_une_reponse_gardee_par_le_broker_ne_compte_pas(self):
        self.assertIsNone(self.given(reply("OK"), retained=True))

    def test_une_reponse_illisible_non_plus(self):
        bad = [b"", b"\xff", b"[]", b"null", b"[" * 2000, b"{}", reply(None), reply("<b>"), reply("OK "), reply(""), reply("OK", None), reply("OK", ["ab"])]
        self.assertIsNone(self.given(*bad))
        self.assertEqual(self.given(*bad, reply("OK")), "OK")

    def test_sans_reponse_il_n_attend_pas_plus_que_prevu(self):
        since = time.monotonic()
        self.assertIsNone(self.given())
        self.assertLess(time.monotonic() - since, 1)

    def test_broker_absent(self):
        with self.assertRaises(Unreachable):
            Orders(lambda order: False).give(FIRST)

    def test_des_ordres_simultanes_ne_se_melangent_pas(self):
        """Deux téléphones désarment avec le même défi : c'est le même ordre, la même signature. Un troisième en donne un autre."""
        sent, results = threading.Semaphore(0), []
        orders = Orders(lambda order: sent.release() or True, seconds=5)
        phones = [threading.Thread(target=lambda order=order: results.append((order, orders.give(order)))) for order in (FIRST, FIRST, SECOND)]
        for phone in phones:
            phone.start()
        self.assertTrue(all(sent.acquire(timeout=5) for _ in phones))
        orders.reply(reply("OK"), False)
        orders.reply(reply("SIGNATURE", SIGNATURES[1]), False)
        for phone in phones:
            phone.join()
        self.assertEqual(sorted(results), [(FIRST, "OK"), (FIRST, "OK"), (SECOND, "SIGNATURE")])
        self.assertEqual(orders._waiting, {})

    def test_le_plus_long_ordre_tient_dans_la_limite(self):
        longest = f"{'A' * 15} 9999 9999 {'0f' * 16} {SIGNATURES[0]}"
        self.assertTrue(ORDER.fullmatch(longest) and len(longest) <= MAX_ORDER)


if __name__ == "__main__":
    unittest.main()
