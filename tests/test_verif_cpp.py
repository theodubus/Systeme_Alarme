"""Ce que lance l'adaptateur C++ (tools/verif/cpp/verifie.py) : il voit un test cassé, un test jamais lancé, et ce qu'il n'a pas pu lancer."""
import contextlib
import io
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from tools.verif.cpp import verifie

ALARM = '#pragma once\n#include "Clock.h"\nint answer();\n'
# Une suite qui parle comme Unity : une ligne par test, le nombre de ratés en code de sortie
SUITE = """#include <cstdio>
#include "Alarm.h"
static int failed = 0;
static void say(const char* name, bool ok) { printf("test_main.cpp:7:%s:%s\\n", name, ok ? "PASS" : "FAIL: Expected 42"); failed += !ok; }
static void test_reponse(void) { say("test_reponse", answer() == 42); }
#ifdef ALARM_CONTRE_EPREUVE
static void test_contre_epreuve(void) { say("test_contre_epreuve", FAUX); }
#endif
// void test_cite_en_commentaire(void)
int main() {
  test_reponse();
#ifdef ALARM_CONTRE_EPREUVE
  test_contre_epreuve();
#endif
  return failed;
}
"""


class Project(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name) / "projet"
        self.write({"lib/Alarm/Alarm.h": ALARM, "lib/Alarm/Alarm.cpp": '#include "Alarm.h"\nint answer() { return NOW; }\n',
                    "lib/Clock/Clock.h": "#pragma once\n#define NOW 42\n", "lib/Radio/Radio.h": "", "lib/Radio/Radio.cpp": "#error jamais compile ici\n",
                    "test/test_alarm/test_main.cpp": SUITE.replace("FAUX", "false")})
        for change in (mock.patch.object(verifie, "ROOT", self.root), mock.patch.object(verifie, "CACHE", self.root / "cache"),
                       mock.patch.object(verifie, "_unity", lambda folder: []), mock.patch.dict(os.environ, {"SOCLE_RAPIDE": "1"})):
            change.start()
            self.addCleanup(change.stop)
        os.environ.pop("GITHUB_ACTIONS", None)
        os.environ.pop("GITHUB_STEP_SUMMARY", None)

    def write(self, files):
        for name, text in files.items():
            (self.root / name).parent.mkdir(parents=True, exist_ok=True)
            (self.root / name).write_text(text, encoding="utf-8")

    def main(self, *arguments):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            code = verifie.main(list(arguments))
        return code, out.getvalue()


class Reading(Project):
    def test_suites_et_modules_trouves_par_leurs_inclusions(self):
        self.write({"test/README.cpp": "", "test/autre/essai.cpp": ""})
        self.assertEqual(verifie.suites(self.root), [self.root / "test/test_alarm"])
        found = verifie.modules(self.root, [self.root / "test/test_alarm/test_main.cpp"])
        self.assertEqual({d.name for d in found}, {"Alarm", "Clock"})

    def test_un_test_cite_en_commentaire_n_est_pas_ecrit(self):
        self.assertEqual(verifie.written(self.root), {"test_alarm/test_reponse": 1})


@unittest.skipUnless(shutil.which("g++"), "g++ absent de cette machine : rien ne se compile")
class ByGcc(Project):
    def test_tout_passe(self):
        code, out = self.main("tests")
        self.assertEqual(code, 0, out)
        self.assertIn("Tests : 1 tests, 1 reussis", out)

    def test_un_test_casse_fait_echouer(self):
        self.write({"lib/Clock/Clock.h": "#pragma once\n#define NOW 41\n"})
        code, out = self.main("tests")
        self.assertEqual(code, 1)
        self.assertIn("en echec : test_alarm/test_reponse", out)

    def test_un_test_ecrit_et_jamais_lance_fait_echouer(self):
        self.write({"test/hors_suite/oublie.cpp": "void test_hors_de_toute_suite(void) {}\n",
                    "test/test_alarm/plus.cpp": "void test_oublie_dans_main(void) {}\n",
                    "test/test_alarm/aides.h": "static inline void test_oublie_dans_un_en_tete(void) {}\n"})
        code, out = self.main("tests")
        self.assertEqual(code, 1)
        for name in ("hors_suite/test_hors_de_toute_suite", "test_alarm/test_oublie_dans_main", "test_alarm/test_oublie_dans_un_en_tete"):
            self.assertIn(f"jamais lance : {name}", out)

    def test_un_test_jamais_lance_ne_se_cache_pas_derriere_un_homonyme(self):
        self.write({"test/test_radio/test_main.cpp": SUITE.replace("FAUX", "false").replace("  test_reponse();\n", "")})
        code, out = self.main("tests")
        self.assertEqual(code, 1)
        self.assertIn("jamais lance : test_radio/test_reponse", out)
        self.write({"test/test_radio/test_main.cpp": SUITE.replace("FAUX", "false"), "test/test_radio/plus.cpp": "static void test_reponse(void) {}\n"})
        code, out = self.main("tests")
        self.assertEqual(code, 1)
        self.assertIn("ecrit deux fois sous le meme nom : test_radio/test_reponse", out)

    def test_une_contre_epreuve_qui_passe_fait_echouer(self):
        self.write({"test/test_alarm/test_main.cpp": SUITE.replace("FAUX", "true")})
        code, out = self.main("tests")
        self.assertEqual(code, 1)
        self.assertIn("n'a pas echoue", out)

    def test_un_code_qui_ne_compile_plus_fait_echouer(self):
        self.write({"lib/Alarm/Alarm.cpp": "int answer() { return RIEN; }\n"})
        code, out = self.main("tests")
        self.assertEqual(code, 1)
        self.assertRegex(out, r"Alarm\.cpp:1:\d+: error:")

    def test_le_rejeu_d_un_correctif_ne_lance_que_ses_fichiers(self):
        self.write({"tools/verif/host-b10/run.sh": "echo le banc\nexit 3\n"})
        self.assertEqual(self.main("tests", "test/test_alarm/test_main.cpp")[0], 0)
        code, out = self.main("tests", "tools/verif/host-b10/driver.cpp", "tools/verif/host-b10/run.sh")
        self.assertEqual((code, out.count("le banc")), (1, 1))
        self.assertEqual(self.main("tests", "test/test_disparu/test_main.cpp")[0], 1)


class ByPlatformIO(Project):
    def test_les_tests_par_platformio(self):
        """Un faux PlatformIO, qui rend le rapport que `REPORT` donne ; à la contre-épreuve, le test faux exprès en échec de plus."""
        self.write({"cache/pio/bin/pio": "\n".join((
            "#!/bin/sh",
            "[ -n \"$PLATFORMIO_BUILD_FLAGS\" ] && false='<testcase name=\"test_contre_epreuve\"><failure/></testcase>'",
            "echo \"<testsuites><testsuite name='native:test_alarm'>$REPORT$false</testsuite></testsuites>\" > \"$5\"",
            "[ -z \"$false\" ]"))})
        (self.root / "cache/pio/bin/pio").chmod(0o755)
        subprocess.run(["git", "init", "-q", str(self.root)], check=True)
        os.environ["GITHUB_ACTIONS"] = "true"
        with mock.patch.object(verifie.urllib.request, "urlopen"):
            for report, code, said in (("<testcase name='test_reponse'/>", 0, "Contre-epreuve : 2 tests, 1 reussis"),
                                       ("<testcase name='test_reponse'><failure/></testcase>", 1, "en echec : test_alarm/test_reponse"),
                                       ("<testcase name='test_autre'/>", 1, "jamais lance : test_alarm/test_reponse"), ("", 1, "aucun test n'a tourne")):
                with self.subTest(report), mock.patch.dict(os.environ, {"REPORT": report}):
                    got, out = self.main("tests")
                    self.assertEqual(got, code, out)
                    self.assertIn(said, out)

    def test_ce_qui_ne_peut_pas_tourner_echoue_en_le_disant(self):
        os.environ["GITHUB_ACTIONS"] = "true"
        with mock.patch.object(shutil, "which", return_value=None):
            for step in ("tests", "firmware"):
                code, out = self.main(step)
                self.assertEqual(code, 1)
                self.assertIn("non lance : PlatformIO n'est pas installe", out)

    def test_le_firmware_se_compile_sans_les_vrais_identifiants(self):
        self.write({".gitignore": "*Config.h\n/cache/\n", "lib/WiFi/WiFiConfig.h": "vrai secret", "lib/WiFi/WiFiConfig.h.example": "modele\n",
                    "lib/MqttLink/MqttConfig.h.example": "modele\n", "cache/pio/bin/pio":
                    '#!/bin/sh\necho "$*" $(cat lib/*/*Config.h) >> "$TRACE"\necho "Flash: [===] 93.5%"\ntest "$3" != "$BROKEN"\n'})
        (self.root / "cache/pio/bin/pio").chmod(0o755)
        subprocess.run(["git", "init", "-q", str(self.root)], check=True)
        trace, page = self.root / "cache/trace", self.root / "cache/page"
        with mock.patch.object(verifie.urllib.request, "urlopen"), \
                mock.patch.dict(os.environ, {"TRACE": str(trace), "GITHUB_STEP_SUMMARY": str(page), "BROKEN": ""}):
            code, out = self.main("firmware")
            self.assertEqual(code, 0, out)
            self.assertEqual(trace.read_text().splitlines()[:2], ["run -e esp32dev modele modele", "run -e essais modele"])
            self.assertIn("Flash: [===] 93.5%", page.read_text())
            os.environ["BROKEN"] = "essais"
            code, out = self.main("firmware")
            self.assertEqual(code, 1)
            self.assertIn("ECHEC pio run -e essais", out)
        self.assertEqual((self.root / "lib/WiFi/WiFiConfig.h").read_text(), "vrai secret")


class Results(unittest.TestCase):
    def test_lire_la_sortie_d_unity(self):
        out = "test/a.cpp:3:test_a:PASS\ntest/a.cpp:9:test_b:FAIL: Expected 1 Was 2\ntest/a.cpp:12:test_c:IGNORE: pas de carte\n3 Tests 1 Failures 1 Ignored"
        self.assertEqual(verifie.read_unity("test_x", out), {"test_x/test_a": True, "test_x/test_b": False, "test_x/test_c": True})

    def test_lire_le_rapport_de_platformio(self):
        report = """<testsuites><testsuite name="native:test_a"><testcase name="test_a"/><testcase name="test_meme_nom"><failure message="x"/></testcase>
          <testcase name="native:test_a"><error type="UnitTestSuiteError"/></testcase></testsuite>
          <testsuite name="native:test_b"><testcase name="test_meme_nom"/></testsuite></testsuites>"""
        self.assertEqual(verifie.read_junit(report), {"test_a/test_a": True, "test_a/test_meme_nom": False, "test_b/test_meme_nom": True})

    def test_les_defauts_d_une_passe(self):
        one, false = {"test_x/test_a": 1}, "test_x/" + verifie.FALSE_TEST
        self.assertEqual(verifie.faults(one, {"test_x/test_a": True}, 0), [])
        self.assertEqual(verifie.faults(one, {"test_x/test_a": True}, -11), ["code de sortie -11 sans test en echec"])
        self.assertIn("aucun test n'a tourne", verifie.faults({}, {}, 0))
        self.assertEqual(verifie.faults(one, {"test_x/test_a": True, false: False}, 1, True), [])
        self.assertEqual(verifie.faults(one, {"test_x/test_a": False, false: False}, 2, True), ["en echec : test_x/test_a"])


if __name__ == "__main__":
    unittest.main()
