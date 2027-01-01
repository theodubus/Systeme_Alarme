"""Les routes du serveur (T-0013, ADR-0010) : l'application WSGI appelée directement, sans réseau."""
import io
import json
import re
import threading
import time
import unittest
import urllib.parse
from pathlib import Path
from unittest import mock

from serveur.alarme import access as module
from serveur.alarme.access import SESSION_S
from serveur.alarme.alarm import Alarm
from serveur.alarme.orders import Orders
from serveur.alarme.web import MAX_BODY, PAGES, App, client_address
from tests.test_access import DAY, NOW, PASSWORD, Case
from tests.test_alarm import event, state

LOCAL, REMOTE = "192.168.1.20", "203.0.113.7"


class Answer:
    def __init__(self, app, method, path, address=REMOTE, cookie="", form=None, **headers):
        """Une requête telle que le reverse proxy la transmet : depuis cette machine, l'adresse du visiteur dans un en-tête."""
        path, _, query = path.partition("?")
        body = form if isinstance(form, bytes) else urllib.parse.urlencode(form or {}).encode()
        environ = {"REQUEST_METHOD": method, "PATH_INFO": path, "QUERY_STRING": query, "REMOTE_ADDR": "127.0.0.1", "HTTP_COOKIE": cookie,
                   "HTTP_X_FORWARDED_FOR": address, "CONTENT_LENGTH": str(len(body)), "wsgi.input": io.BytesIO(body), **headers}
        self.text = b"".join(app(environ, self._start)).decode()

    def _start(self, status, headers):
        self.status, self.headers = int(status.split()[0]), dict(headers)
        self.cookie = self.headers.get("Set-Cookie", "").split(";")[0]


class Web(Case):
    def setUp(self):
        super().setUp()
        self.now = NOW
        self.alarm = Alarm(self.database)
        self.failures = self.folder / "essais-rates.log"
        self.app = self.start(self.alarm, self.access)
        self.access.put("theo", PASSWORD)
        self.access.put("camille", "un autre mot de passe")

    def start(self, alarm, access):
        return App(alarm, access, self.failures, clock=lambda: self.now)

    def ask(self, method, path, **more):
        return Answer(self.app, method, path, **more)

    def login(self, name="theo", password=PASSWORD, **more):
        return self.ask("POST", "/login", form={"name": name, "password": password}, **more)

    def failed(self):
        return self.failures.read_text().splitlines() if self.failures.exists() else []


class Doors(Web):
    def test_sans_session_tout_refuse_sauf_la_connexion(self):
        self.alarm.receive("alarme/state", state(), False, NOW)
        self.alarm.receive("alarme/event", event(0), False, NOW)
        for address in (LOCAL, REMOTE, "127.0.0.1", "::1"):
            for cookie in ("", "__Host-alarme=", "__Host-alarme=invente", "autre=1; __Host-alarme=x"):
                for method, path in (("GET", "/state"), ("GET", "/history"), ("GET", "/page.html"), ("GET", "/inconnu"), ("POST", "/state"),
                                     ("POST", "/"), ("POST", "/arm"), ("HEAD", "/"), ("GET", "//state"), ("GET", "/login/")):
                    answer = self.ask(method, path, address=address, cookie=cookie, HTTP_X_ALARME="1")
                    self.assertEqual((answer.status, answer.text), (401, '{"error":"login"}'), (address, cookie, method, path))
                page = self.ask("GET", "/", address=address, cookie=cookie)
                self.assertEqual((page.status, "Se connecter" in page.text), (200, True))
        self.assertEqual(self.ask("GET", "/login.css").headers["Content-Type"], "text/css; charset=utf-8")

    def test_connecte_l_etat_et_l_historique_repondent(self):
        self.alarm.receive("alarme/presence", b"online", False, NOW)
        self.alarm.receive("alarme/state", state("MOTION", countdown=20), False, NOW)
        for rank in range(3):
            self.alarm.receive("alarme/event", event(rank, t=NOW + rank), False, NOW)
        answer = self.login()
        self.assertEqual((answer.status, answer.headers["Location"]), (303, "/"))
        cookie = answer.cookie
        shown = json.loads(self.ask("GET", "/state", cookie=cookie).text)
        self.assertEqual((shown["state"], shown["link"], shown["last"], shown["access"]), ("MOTION", "online", 3, "theo"))
        self.assertEqual(len(json.loads(self.ask("GET", "/history", cookie=cookie).text)), 3)
        self.assertEqual([e["t"] for e in json.loads(self.ask("GET", f"/history?since={NOW + 1}&until={NOW + 1}", cookie=cookie).text)], [NOW + 1])
        self.assertEqual(self.ask("GET", "/history?since=hier", cookie=cookie).status, 400)
        self.assertNotIn("Se connecter", self.ask("GET", "/", cookie=cookie).text)
        self.assertEqual(self.ask("GET", "/login", cookie=cookie).headers["Location"], "/")
        self.assertEqual((self.ask("GET", "/inconnu", cookie=cookie).status, self.ask("POST", "/state", cookie=cookie).status), (404, 404))

    def test_le_cookie_ne_se_lit_ni_ne_se_vole_facilement(self):
        attributes = self.login().headers["Set-Cookie"].split("; ")
        self.assertRegex(attributes[0], r"^__Host-alarme=[\w-]{43}$")
        self.assertEqual(sorted(attributes[1:]), ["HttpOnly", f"Max-Age={SESSION_S}", "Path=/", "SameSite=Strict", "Secure"])

    def test_le_telephone_garde_le_cookie_aussi_longtemps_que_la_session(self):
        cookie = self.login().cookie
        self.assertNotIn("Set-Cookie", self.ask("GET", "/state", cookie=cookie).headers)
        self.now += DAY + 1
        self.assertEqual(self.ask("GET", "/state", cookie=cookie).cookie, cookie)
        self.now += SESSION_S
        self.assertEqual(self.ask("GET", "/state", cookie=cookie).status, 200)

    def test_une_session_survit_a_un_redemarrage(self):
        cookie = self.login().cookie
        self.database.close()
        database, access = self.open()
        self.app = self.start(Alarm(database), access)
        self.assertEqual(self.ask("GET", "/state", cookie=cookie).status, 200)

    def test_une_session_tombe_avec_son_mot_de_passe_ou_son_acces(self):
        theo, camille = self.login().cookie, self.login("camille", "un autre mot de passe").cookie
        self.access.put("theo", "un nouveau mot de passe")
        self.assertEqual([self.ask("GET", "/state", cookie=c).status for c in (theo, camille)], [401, 200])
        self.access.remove("camille")
        self.assertEqual(self.ask("GET", "/state", cookie=camille).status, 401)
        self.assertEqual((self.login("camille", "un autre mot de passe").status, self.login("theo", "un nouveau mot de passe").status), (401, 303))

    def test_la_page_n_execute_rien_d_ecrit_dedans_ni_venu_d_ailleurs(self):
        for answer in (self.ask("GET", "/"), self.ask("GET", "/state"), self.login()):
            policy = answer.headers["Content-Security-Policy"]
            self.assertIn("default-src 'none'", policy)
            self.assertIn("frame-ancestors 'none'", policy)
            self.assertNotIn("unsafe", policy)
            self.assertEqual((answer.headers["Cache-Control"], answer.headers["X-Content-Type-Options"]), ("no-store", "nosniff"))
            self.assertNotRegex(answer.text, r"<style|<script(?! src)| style=| on\w+=|//")


    def test_la_page_et_ses_fichiers_ne_se_lisent_qu_une_fois_connecte(self):
        cookie = self.login().cookie
        for path, kind in (("/page.css", "text/css; charset=utf-8"), ("/page.js", "text/javascript; charset=utf-8")):
            self.assertEqual(self.ask("GET", path).status, 401)
            answer = self.ask("GET", path, cookie=cookie)
            self.assertEqual((answer.status, answer.headers["Content-Type"]), (200, kind))
            self.assertIn(f'"{path}"', self.ask("GET", "/", cookie=cookie).text)

    def test_ce_qui_precede_une_periode_se_demande_a_part(self):
        self.alarm.receive("alarme/event", event(0, t=NOW - 100), False, NOW)
        cookie = self.login().cookie
        self.assertEqual(json.loads(self.ask("GET", f"/before?at={NOW}", cookie=cookie).text), {"e": "ALARM_ON", "t": NOW - 100})
        self.assertEqual(self.ask("GET", f"/before?at={NOW - 100}", cookie=cookie).text, "null")
        self.assertEqual([self.ask("GET", path, cookie=cookie).status for path in ("/before", "/before?at=hier")], [400, 400])
        self.assertEqual(self.ask("GET", f"/before?at={NOW}").status, 401)


ORDER = f"DISARM {'0f' * 16} {'ab' * 32}"


class Commands(Web):
    """L'ESP32 et le broker sont joués ici : `answers`, ce qu'ils font du prochain ordre."""

    def setUp(self):
        super().setUp()
        self.sent, self.answers = [], []
        self.app = self.start(self.alarm, self.access)
        self.cookie = self.login().cookie

    def start(self, alarm, access):
        self.orders = Orders(self.publish, seconds=0.05)
        return App(alarm, access, self.failures, clock=lambda: self.now, orders=self.orders)

    def publish(self, order):
        self.sent.append(order)
        answer = self.answers.pop(0)
        if answer:
            self.orders.reply(json.dumps({"signature": order.split()[-1], "result": answer}).encode(), False)
        return answer is not False

    def order(self, text=ORDER, cookie=None, **more):
        return self.ask("POST", "/order", cookie=self.cookie if cookie is None else cookie, form=text.encode(), **{"HTTP_X_ALARME": "1", **more})

    def test_un_ordre_part_tel_quel_et_la_reponse_de_l_esp32_revient(self):
        for result in ("OK", "STALE", "SIGNATURE", "ACTION", "DISABLED"):
            self.answers = [result]
            answer = self.order()
            self.assertEqual((answer.status, json.loads(answer.text)), (200, {"result": result}))
        self.assertEqual(self.sent, [ORDER] * 5)

    def test_sans_reponse_et_broker_absent_se_distinguent(self):
        self.answers = [None, False]
        silent, away = self.order(), self.order()
        self.assertEqual([(a.status, json.loads(a.text)) for a in (silent, away)], [(504, {"error": "silent"}), (503, {"error": "broker"})])

    def test_sans_session_ou_sans_en_tete_rien_ne_part(self):
        self.assertEqual(self.order(cookie="").status, 401)
        self.assertEqual(self.order(cookie="__Host-alarme=invente").status, 401)
        self.assertEqual(self.order(HTTP_X_ALARME="").status, 403)
        self.assertEqual((self.ask("GET", "/order", cookie=self.cookie).status, self.ask("OPTIONS", "/order").status), (404, 401))
        self.assertEqual(self.sent, [])

    def test_seul_un_ordre_bien_forme_part(self):
        challenge, signature = ORDER.split()[1:]
        for text in ("", "DISARM", f"DISARM {challenge}", ORDER + "\n", " " + ORDER, ORDER.lower(), ORDER.upper(), ORDER + " " * 200, f"DISARM  {challenge} {signature}",
                     f"DISARM {challenge}0 {signature}", f"DISARM {challenge} {signature[:-1]}", f"{'A' * 16} {challenge} {signature}", f"DÉSARME {challenge} {signature}",
                     f"DELAYS 1 2 3 {challenge} {signature}", f"DELAYS 30000 {challenge} {signature}", f"DELAYS -1 {challenge} {signature}", f"DELAYS ٣ {challenge} {signature}"):
            answer = self.order(text)
            self.assertEqual((answer.status, answer.text), (400, '{"error":"order"}'), text)
        self.assertEqual(self.sent, [])
        self.answers = ["OK"]
        self.assertEqual(self.order(f"DELAYS 30 120 {challenge} {signature}").status, 200)  # des nombres : les délais (T-0015)

    def test_les_delais_exigent_une_session_et_l_en_tete(self):
        """T-0015. La signature, elle, se juge dans l'ESP32 (test/test_server_link)."""
        delays = ORDER.replace("DISARM", "DELAYS 45 60")
        self.assertEqual([self.order(delays, cookie="").status, self.order(delays, HTTP_X_ALARME="").status], [401, 403])
        self.assertEqual(self.sent, [])
        self.answers = ["OK", "BOUNDS"]
        self.assertEqual([json.loads(self.order(delays).text) for _ in range(2)], [{"result": "OK"}, {"result": "BOUNDS"}])
        self.assertEqual(self.sent, [delays] * 2)

    def test_la_page_dit_les_bornes_du_firmware(self):
        root = Path(__file__).parents[1]
        header = (root / "lib/Alarm/Alarm.h").read_text(encoding="utf-8")
        low, high, exit_high = (re.search(rf"\b{name} = (\d+)", header)[1] for name in ("ENTRY_DELAY_MIN_S", "ENTRY_DELAY_MAX_S", "EXIT_DELAY_MAX_S"))
        html, script = ((root / "serveur/alarme/pages" / name).read_text(encoding="utf-8") for name in ("page.html", "page.js"))
        self.assertRegex(html, rf'id="exithelp">[^<]*De 0 à {exit_high}\.<')
        self.assertRegex(html, rf'id="entryhelp">[^<]*De {low} à {high}\.<')
        self.assertIn(f"de 0 à {exit_high} s pour sortir, de {low} à {high} s pour désarmer", script)

    def test_les_ordres_sans_reponse_laissent_des_fils_pour_l_etat(self):
        """Quatre attendent à la fois au plus ; les autres sont renvoyés aussitôt, et une place rendue resert."""
        waiting, go = threading.Semaphore(0), threading.Event()

        def publish(_order):
            waiting.release()
            go.wait(5)
            return True
        with mock.patch.object(self.orders, "_publish", publish):
            busy = [threading.Thread(target=self.order) for _ in range(4)]
            for thread in busy:
                thread.start()
            self.assertTrue(all(waiting.acquire(timeout=5) for _ in busy))
            refused = self.order()
            self.assertEqual((refused.status, json.loads(refused.text)), (503, {"error": "busy"}))
            go.set()
            for thread in busy:
                thread.join()
        self.answers = [False] * 5 + ["OK"]
        self.assertEqual([self.order().status for _ in range(6)], [503] * 5 + [200])


class Attempts(Web):
    def test_les_essais_rates_sont_freines_sans_gener_un_telephone_connecte(self):
        cookie = self.login().cookie
        self.assertEqual([self.login(password=f"faux numero {i}").status for i in range(7)], [401] * 5 + [429] * 2)
        refused = self.login()  # même le bon : sinon, le freinage dirait lequel l'est
        self.assertEqual((refused.status, refused.headers["Retry-After"]), (429, "60"))
        self.assertIn("Réessaie dans 60 s", refused.text)
        self.assertEqual(self.ask("GET", "/state", cookie=cookie).status, 200)
        self.assertEqual(self.login(address=LOCAL).status, 303)
        self.now += 60
        self.assertEqual(self.login().status, 303)

    def test_changer_d_adresse_ne_suffit_pas(self):
        cookie = self.login().cookie
        self.assertEqual([self.login(password="faux", address=f"10.0.0.{i}").status for i in range(70)], [401] * 60 + [429] * 10)
        self.assertEqual(self.ask("GET", "/state", cookie=cookie).status, 200)

    def test_l_en_tete_du_proxy_ne_compte_que_venant_de_cette_machine(self):
        for peer, header, expected in (("127.0.0.1", REMOTE, REMOTE), ("::1", REMOTE, REMOTE), ("127.0.0.1", f"9.9.9.9, {REMOTE}", REMOTE),
                                       ("::ffff:127.0.0.1", REMOTE, REMOTE), ("127.0.0.1", "::ffff:1.2.3.4", "1.2.3.4"),
                                       ("192.168.1.66", REMOTE, "192.168.1.66"), ("127.0.0.1", "", "127.0.0.1"),
                                       ("127.0.0.1", "nimporte quoi", "127.0.0.1"), ("127.0.0.1", "fe80::1%depuis 1.2.3.4", "127.0.0.1")):
            self.assertEqual(client_address({"REMOTE_ADDR": peer, "HTTP_X_FORWARDED_FOR": header}), expected, (peer, header))
        self.assertEqual(client_address({"REMOTE_ADDR": "127.0.0.1"}), "127.0.0.1")
        # Depuis le réseau, choisir une adresse par essai ne contourne rien
        direct = [self.login(password="faux", address=f"10.0.0.{i}", REMOTE_ADDR="192.168.1.66").status for i in range(6)]
        self.assertEqual(direct, [401] * 5 + [429])

    def test_seul_un_mot_de_passe_faux_laisse_sa_ligne(self):
        cookie = self.login().cookie
        self.now += SESSION_S + 1
        for _ in range(3):  # la page d'un téléphone dont la session a expiré
            self.assertEqual(self.ask("GET", "/state", cookie=cookie).status, 401)
        self.ask("GET", "/")
        self.ask("POST", "/login", form={"name": "theo"})
        self.login()
        self.assertEqual(self.failed(), [])
        self.login(password="faux")
        self.login("personne\n2026-01-01 mot de passe faux depuis 1.2.3.4", address="2001:db8::5")
        day = time.strftime("%Y-%m-%d %H:%M:%S%z", time.localtime(self.now))
        self.assertEqual(self.failed(), [f"{day} mot de passe faux depuis {REMOTE}", f"{day} mot de passe faux depuis 2001:db8::5"])

    def test_un_nom_inconnu_repond_comme_un_mot_de_passe_faux(self):
        unknown, wrong = self.login("personne"), self.login(password="faux")
        self.assertEqual((unknown.status, unknown.text), (wrong.status, wrong.text))

    def test_un_autre_site_ne_peut_pas_essayer_a_la_place_de_l_occupant(self):
        for site in ("cross-site", "same-site"):  # same-site : un autre site du même domaine, chez le même Caddy
            self.assertEqual(self.login(password="faux", HTTP_SEC_FETCH_SITE=site).status, 403)
        self.assertEqual(self.failed(), [])
        self.assertEqual(self.login(HTTP_SEC_FETCH_SITE="same-origin").status, 303)

    def test_un_formulaire_aberrant_est_refuse(self):
        for form, status in ((b"x" * 4097, 413), (b"\xff\xfe", 400), (b"", 400), (b"name=theo&password=%ff%fe", 401), ("&".join(["a=1"] * 1000).encode(), 400)):
            self.assertEqual(self.ask("POST", "/login", form=form).status, status, form[:20])
        self.assertEqual(self.ask("POST", "/login", CONTENT_LENGTH="beaucoup").status, 400)

    def test_verifier_des_mots_de_passe_n_occupe_pas_tous_les_fils(self):
        """Deux vérifications à la fois au plus : les autres attendent leur tour chez elles, pas dans le serveur."""
        real, waiting, go = module._hash, threading.Semaphore(0), threading.Event()

        def slow(password, salt):
            waiting.release()
            go.wait(5)
            return real(password, salt)
        with mock.patch.object(module, "_hash", slow):
            busy = [threading.Thread(target=self.login) for _ in range(2)]
            for thread in busy:
                thread.start()
            self.assertTrue(waiting.acquire(timeout=5) and waiting.acquire(timeout=5))
            self.assertEqual(self.login().status, 429)
            go.set()
            for thread in busy:
                thread.join()
        self.assertEqual(self.login().status, 303)


class Proxy(unittest.TestCase):
    def test_il_retient_plus_que_la_plus_longue_requete(self):
        """Une requête plus longue que sa réserve passe inachevée : le serveur doit alors la refuser sans attendre la suite."""
        kept = re.search(r"^\s*request_buffers (\d+)KB$", (PAGES.parents[1] / "Caddyfile").read_text(), re.M)
        self.assertGreater(int(kept[1]) * 1000, MAX_BODY)


class Pages(unittest.TestCase):
    def test_le_formulaire_se_remplit_tout_seul(self):
        """Ce que le gestionnaire de mots de passe du téléphone cherche."""
        page = Answer(App(None, None, None), "GET", "/").text
        self.assertTrue(re.search(r'<input[^>]*autocomplete="username"', page) and re.search(r'<input[^>]*type="password"[^>]*autocomplete="current-password"', page))


if __name__ == "__main__":
    unittest.main()
