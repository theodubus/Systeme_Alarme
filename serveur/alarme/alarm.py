"""Ce que dit l'ESP32 (ADR-0008) : le dernier état et la présence, en mémoire, que le broker redonne à chaque connexion ; les
événements, dans la base.
"""
import json
import logging
import re
import threading

SILENT_S = 60  # l'ESP32 dit son état toutes les 20 s : muet plus longtemps, la liaison est bloquée, même « online »
FIRST_DATE = 1704067200  # avant 2024, une horloge pas à l'heure (ADR-0006)
MAX_INT = 2**32 - 1

log = logging.getLogger("alarme")


def _integer(value, low=0):
    if type(value) is not int or not low <= value <= MAX_INT:
        raise ValueError(f"nombre attendu : {value!r}")
    return value


def _text(value, pattern):
    if not isinstance(value, str) or not re.fullmatch(pattern, value, re.ASCII):
        raise ValueError(f"texte inattendu : {value!r}")
    return value


def _date(value):
    return None if value is None else _integer(value, FIRST_DATE)


class Alarm:
    def __init__(self, database):
        self._database = database
        self._lock = threading.Lock()
        self._state = self._presence = self._heard = None

    def receive(self, topic, payload, retained, now):
        """Un message du broker. Illisible, il est jeté : le refuser le ferait revenir sans fin. Une erreur de la base, elle,
        remonte : le message n'est alors pas accusé, et revient."""
        try:
            message = self._parse(topic, payload)
        except (ValueError, KeyError, TypeError, RecursionError) as error:
            log.warning("Message illisible sur %s, ignoré : %s", topic, str(error)[:200])
            return
        if topic == "alarme/event":
            self._keep(message, now)
        elif topic == "alarme/presence":
            with self._lock:
                self._presence = message
        elif topic == "alarme/state":
            with self._lock:
                self._state = message
                if not retained:
                    self._heard = now
                elif message["t"]:  # gardé par le broker : il date de quand l'ESP32 l'a dit
                    self._heard = max(self._heard or 0, min(message["t"], now))

    @staticmethod
    def _parse(topic, payload):
        if topic == "alarme/presence":
            return _text(payload.decode(), "online|offline")
        if topic == "alarme/event":
            event = json.loads(payload)
            series, rank = _text(event["id"], r"[0-9a-f]{8}-\d{1,10}").split("-")
            t = _date(event["t"])
            return {"series": series, "rank": _integer(int(rank)), "e": _text(event["e"], "[A-Z_]{1,15}"),
                    "t": t, "age": _integer(event["age"]) if t is None else 0}
        if topic == "alarme/state":
            state = json.loads(payload)
            return {"state": _text(state["state"], "[A-Z_]{1,20}"), "t": _date(state["t"]),
                    "challenge": _text(state["challenge"], "[0-9a-f]{0,64}"),
                    **{name: _integer(state[name]) for name in ("countdown", "entryDelay", "exitDelay")}}
        return None

    def _keep(self, event, now):
        # Sans date, l'événement prend celle d'ici moins son âge. Approximative : il a pu attendre chez le broker
        approx = event["t"] is None
        t = max(0, int(now) - event["age"]) if approx else event["t"]
        with self._database.write() as db:
            known = db.execute("SELECT e FROM event WHERE series = ? AND rank = ?", (event["series"], event["rank"])).fetchone()
            if not known:
                db.execute("INSERT INTO event (series, rank, e, t, approx) VALUES (?, ?, ?, ?, ?)",
                           (event["series"], event["rank"], event["e"], t, approx))
        if known and known[0] != event["e"]:
            log.warning("%s porte le numéro %s-%s, déjà pris par %s : ignoré", event["e"], event["series"], event["rank"], known[0])

    def state(self, now):
        """Le dernier état, sous les noms de l'ESP32, et `link` : `online`, `silent` (muet), `offline` (absent), ou `unknown`
        (rien reçu). `heard` : quand il a parlé pour la dernière fois. `last` : le dernier événement gardé."""
        with self._lock:
            state, presence, heard = dict(self._state or {}), self._presence, self._heard
        if state:  # le compte à rebours a continué depuis
            state["countdown"] = max(0, state["countdown"] - max(0, int(now - heard))) if heard else 0
        if not state and not presence:
            link = "unknown"
        elif presence == "offline":
            link = "offline"
        else:
            link = "online" if heard and now - heard <= SILENT_S else "silent"
        last = self._database.read("SELECT COALESCE(MAX(seq), 0) FROM event")[0][0]
        return {**state, "link": link, "heard": heard and int(heard), "last": last}

    def before(self, at):
        """Le dernier événement d'avant cet instant qui dit si l'alarme était armée, ou None : une période commence dans l'état qu'il
        laisse. Un redémarrage n'en dit rien, l'ESP32 reprend son état."""
        rows = self._database.read("SELECT e, t FROM event WHERE t < ? AND e NOT LIKE 'BOOT%' ORDER BY t DESC, seq DESC LIMIT 1", at)
        return {"e": rows[0][0], "t": rows[0][1]} if rows else None

    def history(self, since=0, until=MAX_INT):
        """Les événements de la période, du plus ancien au plus récent. `approx` : date approximative. `lost` : tant d'événements
        manquent juste avant celui-là, d'après les rangs ; pas ceux d'avant la mise en service du serveur."""
        rows = self._database.read("""
            SELECT e, t, approx, lost FROM (
                SELECT seq, e, t, approx, rank - 1 - LAG(rank, 1,
                    CASE series WHEN (SELECT series FROM event ORDER BY seq LIMIT 1) THEN rank - 1 ELSE -1 END
                ) OVER (PARTITION BY series ORDER BY rank) AS lost FROM event
            ) WHERE t BETWEEN ? AND ? ORDER BY t, seq""", since, until)
        return [{"e": e, "t": t, **({"approx": True} if approx else {}), **({"lost": lost} if lost else {})} for e, t, approx, lost in rows]
