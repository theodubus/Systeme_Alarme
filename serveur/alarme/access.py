"""Qui entre (ADR-0010) : les accès, un nom et un mot de passe haché ; les sessions des téléphones ; le freinage des essais ratés."""
import hashlib
import hmac
import ipaddress
import math
import secrets
import sqlite3
import threading
import unicodedata

MIN_PASSWORD = 12
MAX_PASSWORD = 200
SESSION_S = 180 * 86400  # après le dernier usage
RENEW_S = 86400          # une session ne s'écrit qu'une fois par jour, pas à chaque question de la page
SCRYPT = {"n": 2**15, "r": 8, "p": 3}  # 32 Mo et un quart de seconde environ : un essai coûte, une base volée se casse mal


def _clean(text):
    """Le même mot tapé sur un téléphone ou sur le mini PC : ses accents peuvent être codés autrement."""
    return unicodedata.normalize("NFC", text)


def _name(text):
    return _clean(text).strip().casefold()  # un clavier de téléphone met une majuscule au premier mot


def _hash(password, salt):
    return salt.hex() + ":" + hashlib.scrypt(_clean(password).encode("utf-8", "replace"), salt=salt, maxmem=2**26, **SCRYPT).hex()


def _digest(token):
    return hashlib.sha256(token.encode("utf-8", "replace")).hexdigest()


class Access:
    def __init__(self, database):
        self._database = database
        self._nobody = _hash("", bytes(16))

    def names(self):
        return [name for name, in self._database.read("SELECT name FROM access ORDER BY name")]

    def put(self, name, password):
        """Ajoute un accès, ou change son mot de passe : ses téléphones doivent alors se reconnecter. Rend vrai s'il existait."""
        name = _name(name)
        if not 1 <= len(name) <= 40 or not name.isprintable():
            raise ValueError("Un nom fait de 1 à 40 caractères")
        if not MIN_PASSWORD <= len(_clean(password)) <= MAX_PASSWORD:
            raise ValueError(f"Un mot de passe fait de {MIN_PASSWORD} à {MAX_PASSWORD} caractères")
        hashed = _hash(password, secrets.token_bytes(16))
        with self._database.write() as db:
            known = db.execute("DELETE FROM access WHERE name = ?", (name,)).rowcount
            db.execute("DELETE FROM session WHERE access = ?", (name,))
            db.execute("INSERT INTO access VALUES (?, ?)", (name, hashed))
        return bool(known)

    def remove(self, name):
        """Retire un accès et déconnecte ses téléphones. Rend faux s'il n'existait pas."""
        with self._database.write() as db:
            db.execute("DELETE FROM session WHERE access = ?", (_name(name),))
            return bool(db.execute("DELETE FROM access WHERE name = ?", (_name(name),)).rowcount)

    def login(self, name, password, now):
        """Le jeton d'une nouvelle session, ou None : nom inconnu ou mot de passe faux, sans dire lequel, ni par la durée."""
        name = _name(name)
        row = self._database.read("SELECT password FROM access WHERE name = ?", name)
        expected = row[0][0] if row else self._nobody
        right = hmac.compare_digest(_hash(password[:MAX_PASSWORD + 1], bytes.fromhex(expected.split(":")[0])), expected)
        if not row or not right:
            return None
        token = secrets.token_urlsafe(32)
        with self._database.write() as db:
            db.execute("DELETE FROM session WHERE used < ?", (int(now) - SESSION_S,))
            # Le mot de passe a pu changer pendant le calcul : la session ne naît que s'il vaut toujours
            made = db.execute("INSERT INTO session SELECT ?, name, ? FROM access WHERE name = ? AND password = ?",
                              (_digest(token), int(now), name, expected)).rowcount
        return token if made else None

    def session(self, token, now):
        """Le nom de l'accès de cette session, et si elle vient d'être prolongée ; ou None."""
        row = self._database.read("SELECT access, used FROM session WHERE token = ? AND used >= ?", _digest(token), int(now) - SESSION_S)
        if not row:
            return None
        name, used = row[0]
        if now - used <= RENEW_S:
            return name, False
        try:
            with self._database.write() as db:
                db.execute("UPDATE session SET used = ? WHERE token = ?", (int(now), _digest(token)))
        except sqlite3.OperationalError:  # disque plein : le téléphone doit pouvoir désarmer quand même
            return name, False
        return name, True


class Throttle:
    """Des essais en réserve, par adresse et en tout, qui reviennent avec le temps. Un essai se prend avant de vérifier le mot de
    passe et se rend s'il est bon : des essais simultanés n'y échappent pas."""

    def __init__(self, address=(5, 60), total=(60, 10)):  # combien en réserve, et une de plus toutes les tant de secondes
        self._limits = {"address": address, "total": total}
        self._lock = threading.Lock()
        self._used = {}  # par adresse, et "" pour toutes : essais pris et pas encore revenus, à tel instant

    @staticmethod
    def _key(address):
        # Un abonné a tout un /64 en IPv6 : une adresse ne le désigne pas
        address = ipaddress.ip_address(address)
        return str(address if address.version == 4 else ipaddress.ip_network((address, 64), strict=False))

    def _taken(self, key, now):
        used, since = self._used.get(key, (0, now))
        return max(0, used - max(0, now - since) / self._limits["address" if key else "total"][1])

    def take(self, address, now):
        """Prend un essai et rend 0 ; ou rend les secondes entières à attendre, sans rien prendre."""
        with self._lock:
            keys = (self._key(address), "")
            waits = [(self._taken(key, now) - limit + 1) * every
                     for key, (limit, every) in zip(keys, (self._limits["address"], self._limits["total"]))]
            wait = math.ceil(max(waits) - 1e-6)
            if wait > 0:
                return wait
            # Une adresse dont tout est revenu s'oublie : la table reste petite
            self._used = {key: (used, now) for key in self._used if (used := self._taken(key, now))}
            for key in keys:
                self._used[key] = (self._taken(key, now) + 1, now)
            return 0

    def give_back(self, address, now):
        with self._lock:
            for key in (self._key(address), ""):
                self._used[key] = (max(0, self._taken(key, now) - 1), now)
