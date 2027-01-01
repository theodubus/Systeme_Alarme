"""Le client MQTT. Deux connexions au broker, qui ne se gênent pas : les événements, accusés une fois gardés ; l'état et les ordres."""
import logging
import threading
import time

import paho.mqtt.client as mqtt

from .orders import Orders

RETRY_S = 5

log = logging.getLogger("alarme")


class Link:
    def __init__(self, alarm, port, password):
        self.orders = Orders(self._send)
        self._alarm, self._port, self._password = alarm, port, password
        self._ready = None  # la connexion qui porte les ordres, une fois abonnée aux réponses

    def start(self):
        # Un nom fixe et une session gardée : pendant un arrêt du serveur, le broker garde les événements. La base en refuse un (disque
        # plein) : il n'est pas accusé, on quitte le broker, qui le redonnera, sans fin s'il le faut
        self._begin("événements", ("alarme/event",), RETRY_S, client_id="alarme-serveur", clean_session=False)
        # Coupée, celle-ci n'est pas reprise mais refaite : paho renverrait sinon, plus tard, un ordre déjà dit sans réponse
        self._begin("état et ordres", ("alarme/state", "alarme/presence", "alarme/reply"), 1,
                    client_id="alarme-serveur-ordres", clean_session=True, reconnect_on_failure=False)

    def _begin(self, name, topics, retry, **options):
        threading.Thread(target=self._run, args=(name, topics, retry, options), daemon=True).start()

    def _run(self, name, topics, retry, options):
        """Ne rend jamais la main."""
        said = [None]

        def say(text):
            """La même chose se dit une fois, pas à chaque essai."""
            if text != said[0]:
                log.info("%s : %s", text, name)
                said[0] = text

        while True:
            client = self._client(topics, retry, options, say)
            try:
                client.loop_forever(retry_first_connection=True)
            except Exception:
                log.exception("Liaison arrêtée, reprise dans %s s : %s", retry, name)
            if self._ready is client:
                self._ready = None
            client.disconnect()
            time.sleep(retry)

    def _client(self, topics, retry, options, say):
        if hasattr(mqtt, "CallbackAPIVersion"):  # paho-mqtt 2
            options = {**options, "callback_api_version": mqtt.CallbackAPIVersion.VERSION2}
        client = mqtt.Client(**options)
        client.username_pw_set("serveur", self._password)
        client.reconnect_delay_set(1, 2 * retry)

        def connected(_client, _userdata, _flags, code, _properties=None):
            if code != 0:
                return say(f"Le broker refuse la connexion ({mqtt.connack_string(code) if isinstance(code, int) else code})")
            client.subscribe([(topic, 1) for topic in topics])  # à chaque fois : il redonne l'état et la présence

        def subscribed(_client, _userdata, _mid, codes, _properties=None):
            if any(getattr(code, "value", code) >= 128 for code in codes):
                return say("Le broker ne laisse pas lire ce que dit l'alarme")
            say("Connecté au broker")
            if "alarme/reply" in topics:
                self._ready = client

        client.on_connect, client.on_subscribe, client.on_message = connected, subscribed, self._message
        client.on_connect_fail = lambda *_: say(f"Broker injoignable sur 127.0.0.1:{self._port}")
        client.connect_async("127.0.0.1", self._port, keepalive=30)
        return client

    def _send(self, order):
        client = self._ready
        return client is not None and client.is_connected() and client.publish("alarme/order", order, qos=1).rc == mqtt.MQTT_ERR_SUCCESS

    def _message(self, _client, _userdata, message):
        if message.topic == "alarme/reply":
            self.orders.reply(message.payload, message.retain)
        else:
            self._alarm.receive(message.topic, message.payload, message.retain, time.time())
