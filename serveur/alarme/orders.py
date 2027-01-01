"""Un ordre qu'un téléphone a signé part vers l'ESP32, et sa réponse revient (ADR-0008). Rien ici ne juge la signature : la clé n'est que
dans les téléphones et l'ESP32.
"""
import json
import logging
import queue
import re
import threading

REPLY_S = 5  # l'ESP32 répond en moins d'une seconde ; au-delà, il n'a pas reçu l'ordre
# `<ACTION> <défi> <signature>`, l'action suivie au besoin de nombres : ce que l'ESP32 sait lire, et rien d'autre
ORDER = re.compile(r"[A-Z]{1,15}(?: \d{1,4}){0,2} [0-9a-f]{32} [0-9a-f]{64}", re.ASCII)
MAX_ORDER = 160

log = logging.getLogger("alarme")


class Unreachable(Exception):
    """Le broker est absent : l'ordre n'est pas parti."""


class Orders:
    def __init__(self, publish, seconds=REPLY_S):
        """`publish` : envoie l'ordre, ou rend faux si le broker est absent."""
        self._publish, self._seconds = publish, seconds
        self._lock = threading.Lock()
        self._waiting = {}  # par signature : ceux qui attendent sa réponse. Deux téléphones peuvent signer le même ordre du même défi

    def give(self, order):
        """Transmet un ordre et rend ce que l'ESP32 y répond, ou None s'il se tait."""
        signature, answer = order.rsplit(" ", 1)[1], queue.SimpleQueue()
        with self._lock:
            self._waiting.setdefault(signature, []).append(answer)
        try:
            if not self._publish(order):
                raise Unreachable
            return answer.get(timeout=self._seconds)
        except queue.Empty:
            return None
        finally:
            with self._lock:
                self._waiting[signature].remove(answer)
                if not self._waiting[signature]:
                    del self._waiting[signature]

    def reply(self, payload, retained):
        """Une réponse de l'ESP32. Gardée par le broker, elle répond à un ordre d'avant."""
        if retained:
            return
        try:
            reply = json.loads(payload)
            signature, result = str(reply["signature"]), re.fullmatch("[A-Z_]{1,15}", reply["result"], re.ASCII)[0]
        except (ValueError, KeyError, TypeError, RecursionError) as error:
            log.warning("Réponse illisible, ignorée : %s", str(error)[:200])
            return
        with self._lock:
            for answer in self._waiting.get(signature, ()):
                answer.put(result)
