"""Le vrai serveur du mini PC, sans broker ni ESP32 : ce qu'ils disent vient de l'entrée standard, une ligne de JSON à la fois.
  ["dit", "state", {…}, false]     un message de l'ESP32 sur alarme/state ; true : gardé par le broker
  ["repond", "STALE", "OK"]        ce qu'il répondra aux ordres suivants ; null : rien ; "absent" : le broker n'est pas là
Écrit une ligne `ORDRE …` par ordre transmis.   sans-broker.py <dossier> <port>, depuis serveur/
"""
import json
import logging
import sys
import threading
import time
from pathlib import Path

import waitress

sys.path.insert(0, "")
from alarme.access import Access
from alarme.alarm import Alarm
from alarme.database import Database
from alarme.orders import Orders
from alarme.web import App

folder = Path(sys.argv[1])
database = Database(folder / "alarme.sqlite")
alarm, answers = Alarm(database), []


def publish(order):
    print("ORDRE", order, flush=True)
    result = answers.pop(0) if answers else None
    if result not in (None, "absent"):
        orders.reply(json.dumps({"signature": order.split(" ")[-1], "result": result}), False)
    return result != "absent"


def listen():
    for line in sys.stdin:
        what, *rest = json.loads(line)
        if what == "repond":
            answers[:] = rest
        else:
            topic, message, retained = rest
            alarm.receive(f"alarme/{topic}", (message if isinstance(message, str) else json.dumps(message)).encode(), retained, time.time())
        print("LU", flush=True)


orders = Orders(publish, seconds=1)
logging.basicConfig(level=logging.INFO, format="%(message)s", stream=sys.stdout)
threading.Thread(target=listen, daemon=True).start()
waitress.serve(App(alarm, Access(database), folder / "essais-rates.log", orders=orders), host="127.0.0.1", port=int(sys.argv[2]), threads=8)
