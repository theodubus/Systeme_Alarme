#!/usr/bin/env python3
"""Ce que l'adaptateur C++ du socle lance : les tests Unity de test/, et la compilation du firmware.

  verifie.py tests               tous les tests, puis la contre-épreuve : un test faux exprès doit échouer, et lui seul
  verifie.py tests <fichier…>    le rejeu d'un correctif : la suite de chaque fichier, ou le banc pour ceux de host-b10/
  verifie.py firmware            `pio run` : le firmware normal, puis celui d'essais sans serveur, depuis les seuls modèles .example

Les tests passent par PlatformIO s'il répond, sinon par g++ et Unity. La CI (GITHUB_ACTIONS) n'accepte pas ce repli ; un rejeu, et une
vérification rapide (SOCLE_RAPIDE), vont droit à g++. PlatformIO travaille dans une copie : ni ses fichiers, ni les vrais identifiants
de cet ordinateur ne s'en mêlent. Une étape qui ne peut pas tourner échoue en le disant.
"""
import collections
import concurrent.futures
import os
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.request
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
CACHE = Path(os.environ.get("VERIF_DIR") or Path.home() / ".cache/alarme-verif")
BENCH = "tools/verif/host-b10/"
REGISTRY = "https://api.registry.platformio.org/v3/packages/platformio/platform/native"
UNITY = ("https://github.com/ThrowTheSwitch/Unity", "v2.6.1")  # la version que PlatformIO prend (platformio.ini)
FALSE_TEST, FALSE_FLAG = "test_contre_epreuve", "-DALARM_CONTRE_EPREUVE"


class CannotRun(Exception):
    """Ce qui manque à cette machine."""


def suites(root):
    """Les dossiers que `pio test` prend : test_*, où qu'ils soient sous test/."""
    return sorted({p.parent for p in (root / "test").rglob("*.cpp") if p.parent.name.startswith("test_")})


def written(root):
    """Les tests écrits sous test/, lancés ou non, sauf celui de la contre-épreuve : {« suite/test » : combien de fois}. Un fichier
    hors de toute suite donne le nom de son dossier : PlatformIO ne le lancera pas."""
    found, known = collections.Counter(), suites(root)
    for f in sorted(p for p in (root / "test").rglob("*") if p.suffix in (".cpp", ".h", ".hpp", ".c")):
        text = re.sub(r"//[^\n]*|/\*.*?\*/", "", f.read_text(encoding="utf-8"), flags=re.S)
        folder = next((d for d in f.parents if d in known), f.parent)
        found.update(f"{_name(root, folder)}/{test}" for test in re.findall(r"\bvoid\s+(test_\w+)\s*\([^)]*\)\s*\{", text) if test != FALSE_TEST)
    return found


def _name(root, folder):
    """Le nom que PlatformIO donne à une suite : son chemin sous test/."""
    return folder.relative_to(root / "test").as_posix()


def modules(root, sources):
    """Les dossiers de lib/ dont ces fichiers ont besoin, de proche en proche."""
    headers = {h.name: h.parent for h in (root / "lib").glob("*/*.h")}
    found, todo = [], list(sources)
    while todo:
        for name in re.findall(r'^\s*#\s*include\s+"([^"]+)"', todo.pop().read_text(encoding="utf-8"), re.M):
            folder = headers.get(name)
            if folder and folder not in found:
                found.append(folder)
                todo += [*folder.glob("*.h"), *folder.glob("*.cpp")]
    return found


def faults(expected, results, code, false_test=False):
    """Ce qui ne va pas dans ces résultats, {« suite/test » : réussi ?}, et ce code de sortie."""
    false = {name: passed for name, passed in results.items() if false_test and name.endswith("/" + FALSE_TEST)}
    found = [f"en echec : {name}" for name, passed in sorted(results.items()) if not passed and name not in false]
    found += [f"ecrit dans test/ et jamais lance : {name}" for name in sorted(set(expected) - set(results))]
    # L'un pourrait ne jamais tourner, caché derrière l'autre
    found += [f"ecrit deux fois sous le meme nom : {name}" for name, times in sorted(expected.items()) if times > 1]
    if false_test and (not false or any(false.values())):
        found.append(f"contre-epreuve : {FALSE_TEST}, faux expres, n'a pas echoue")
    if not results:
        found.append("aucun test n'a tourne")
    if code and not found and not false_test:
        found.append(f"code de sortie {code} sans test en echec")
    return found


def _merge(verdicts):
    """Un test lancé deux fois : un échec ne se cache pas derrière une réussite."""
    results = {}
    for name, passed in verdicts:
        results[name] = passed and results.get(name, True)
    return results


def read_unity(suite, output):
    """{« suite/test » : réussi ?}, lu dans la sortie d'un programme Unity ; un test ignoré, avec sa raison, n'est pas un échec."""
    return _merge((f"{suite}/{name}", verdict != "FAIL") for name, verdict in re.findall(r"^.+?:\d+:(test_\w+):(PASS|FAIL|IGNORE)\b", output, re.M))


def read_junit(text):
    """{« suite/test » : réussi ?}, lu dans le rapport JUnit de PlatformIO : ses suites s'y nomment `native:<suite>`, et il y ajoute
    une ligne à lui quand un programme échoue."""
    return _merge((f"{suite.get('name').split(':', 1)[-1]}/{case.get('name')}", case.find("failure") is None and case.find("error") is None)
                  for suite in ET.fromstring(text).iter("testsuite") for case in suite.iter("testcase") if case.get("name", "").startswith("test_"))


def _run(command, **options):
    """(code de sortie, sortie) d'une commande."""
    done = subprocess.run([str(c) for c in command], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", **options)
    return done.returncode, done.stdout


def _judge(title, expected, code, output, results, false_test=False):
    """Dit le résultat d'une passe, la sortie entière si elle a un défaut ; vrai si elle n'en a pas."""
    found = faults(expected, results, code, false_test)
    print(f"{title} : {len(results)} tests, {sum(results.values())} reussis", *(f"  ECHEC {f}" for f in found), *([output] if found else []), sep="\n", flush=True)
    return not found


# --- PlatformIO

def _find_pio():
    """Celui qu'outils.sh a posé, ou celui de cet ordinateur, si son registre répond : sinon, il met une minute à échouer."""
    own = CACHE / "pio/bin/pio"
    pio = own if own.exists() else shutil.which("pio")
    if not pio:
        raise CannotRun("PlatformIO n'est pas installe (tools/verif/cpp/outils.sh)")
    try:
        urllib.request.urlopen(REGISTRY, timeout=10).close()
    except OSError as error:
        raise CannotRun(f"le registre de PlatformIO ne repond pas ({error})") from None
    return pio


def _copy(folder):
    """Le projet tel que git le voit, sans ce qu'il ignore, avec les identifiants factices des modèles."""
    listed = subprocess.run(["git", "ls-files", "-co", "--exclude-standard", "-z"], cwd=ROOT, check=True, capture_output=True, text=True).stdout
    for name in filter(None, listed.split("\0")):
        if (ROOT / name).is_file():
            (folder / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / name, folder / name)
    for model in (folder / "lib").rglob("*.h.example"):
        shutil.copy2(model, model.with_suffix(""))


def _pio(pio, folder, *arguments, **more):
    return _run([pio, *arguments], cwd=folder, env={**os.environ, "PLATFORMIO_SETTING_ENABLE_TELEMETRY": "no", **more})


def _tests_by_pio(pio, false_test):
    with tempfile.TemporaryDirectory() as name:
        folder, report = Path(name), Path(name) / "tests.xml"
        _copy(folder)
        code, output = _pio(pio, folder, "test", "-e", "native", "--junit-output-path", report,
                            **({"PLATFORMIO_BUILD_FLAGS": FALSE_FLAG} if false_test else {}))
        return code, output, read_junit(report.read_text(encoding="utf-8")) if report.is_file() else {}


def _summary(title, text):
    """Dit un résultat, et le garde sur la page de l'exécution : le socle ne montre d'une étape que son échec."""
    print(title, text, sep="\n", flush=True)
    if os.environ.get("GITHUB_STEP_SUMMARY"):
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as page:
            page.write(f"### {title}\n\n```\n{text}\n```\n")


def _build_firmware():
    pio = _find_pio()
    with tempfile.TemporaryDirectory() as name:
        folder = Path(name)
        _copy(folder)
        for environment in ("esp32dev", "essais"):
            if environment == "essais":  # comme chez qui n'a pas de serveur
                (folder / "lib/MqttLink/MqttConfig.h").unlink()
            code, output = _pio(pio, folder, "run", "-e", environment)
            if code:
                print(output, f"ECHEC pio run -e {environment}", sep="\n")
                return False
            _summary(f"Taille du firmware ({environment})", "\n".join(re.findall(r"^(?:RAM|Flash):.*", output, re.M)))
        _summary("Plateforme et paquets installes", _pio(pio, folder, "pkg", "list", "-e", "esp32dev")[1].strip())
    return True


# --- g++ et Unity

def _unity(folder):
    """Ce qu'il faut ajouter à g++ pour lier Unity."""
    source = CACHE / "unity"
    if not (source / "src/unity.c").is_file():
        shutil.rmtree(source, ignore_errors=True)
        code, output = _run(["git", "clone", "-q", "--depth", "1", "-c", "advice.detachedHead=false", "--branch", UNITY[1], UNITY[0], source])
        if code:
            raise CannotRun(f"Unity ne se telecharge pas : {output.strip()[-300:]}")
    code, output = _run(["gcc", "-c", source / "src/unity.c", "-o", folder / "unity.o"])
    if code:
        raise CannotRun(f"Unity ne se compile pas : {output}")
    return ["-I", source / "src", folder / "unity.o"]


def _suite_by_gcc(suite, unity, folder, false_test=False):
    name = _name(ROOT, suite)
    sources, program = sorted(suite.glob("*.cpp")), folder / (name.replace("/", "-") + "-faux" * false_test)
    libraries = modules(ROOT, [*sources, *suite.glob("*.h")])
    code, built = _run(["g++", "-Wall", "-Wextra", *([FALSE_FLAG] if false_test else []), *(x for d in libraries for x in ("-I", d)), *sources,
                        *(f for d in libraries for f in sorted(d.glob("*.cpp"))), *unity, "-o", program])
    if code:
        return code, built, {}
    try:
        code, output = _run([program], timeout=60)
    except subprocess.TimeoutExpired:
        return 124, f"{built}{name} : pas fini en 60 s", {}
    return code, built + output, read_unity(name, output)


def _tests_by_gcc():
    """Les deux passes, chaque suite compilée en même temps que les autres."""
    with tempfile.TemporaryDirectory() as name, concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        unity = _unity(Path(name))
        passes = [[pool.submit(_suite_by_gcc, suite, unity, Path(name), false_test) for suite in suites(ROOT)] for false_test in (False, True)]
        for one in passes:
            codes, outputs, results = zip(*(suite.result() for suite in one))
            yield max(codes, key=abs), "\n".join(outputs), _merge(item for r in results for item in r.items())


def _replay(files):
    """Ces fichiers seulement, que le socle a posés sur le commit d'avant le correctif."""
    chosen = [suite for suite in suites(ROOT) if any((ROOT / f).parent == suite for f in files)]
    bench = any(f.startswith(BENCH) for f in files)
    good = [bool(chosen or bench)]
    if bench:
        code, output = _run(["bash", ROOT / BENCH / "run.sh"])
        print(output)
        good.append(not code)
    if chosen:
        with tempfile.TemporaryDirectory() as name:
            unity, expected = _unity(Path(name)), written(ROOT)
            for suite in chosen:
                own = {test: times for test, times in expected.items() if test.rpartition("/")[0] == _name(ROOT, suite)}
                good.append(_judge(suite.name, own, *_suite_by_gcc(suite, unity, Path(name))))
    return all(good)


def _run_tests(files=()):
    if files:
        return _replay(files)
    in_ci = os.environ.get("GITHUB_ACTIONS") == "true"
    try:
        if os.environ.get("SOCLE_RAPIDE") and not in_ci:
            raise CannotRun("verification rapide")
        pio = _find_pio()
    except CannotRun as reason:
        if in_ci:
            raise
        tool, passes = f"g++, sans PlatformIO ({reason})", _tests_by_gcc()
    else:
        tool, passes = "PlatformIO", (_tests_by_pio(pio, false_test) for false_test in (False, True))
    expected = written(ROOT)
    print(f"Tests sur hote par {tool}")
    return all([_judge(title, expected, *one, false_test) for title, one, false_test in zip(("Tests", "Contre-epreuve"), passes, (False, True))])


def main(arguments):
    try:
        if arguments[:1] == ["tests"]:
            return 0 if _run_tests(arguments[1:]) else 1
        if arguments == ["firmware"]:
            return 0 if _build_firmware() else 1
    except CannotRun as reason:
        print(f"ECHEC non lance : {reason}")
        if arguments == ["firmware"]:
            print("Sans PlatformIO, tools/verif/esp32-build/build.sh compile et lie le meme code ; il ne remplace pas cette etape.")
        return 1
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
