"""Les routes, en application WSGI, derrière un reverse proxy qui porte le HTTPS (ADR-0010). Sans session, seule la connexion répond."""
import ipaddress
import json
import threading
import time
import urllib.parse
from pathlib import Path

from .access import SESSION_S, Throttle
from .orders import MAX_ORDER, ORDER, Unreachable

PAGES = Path(__file__).parent / "pages"
# __Host- : un autre site du même domaine ne peut pas poser ce cookie à notre place
COOKIE = "__Host-alarme"
MAX_BODY = 4096
# Vérifier un mot de passe, ou attendre la réponse de l'ESP32, occupe un des 8 fils : il en reste toujours pour dire l'état
LOGINS_AT_ONCE, ORDERS_AT_ONCE = 2, 4
HEADERS = [
    ("Cache-Control", "no-store"),
    ("Content-Security-Policy", "default-src 'none'; script-src 'self'; style-src 'self'; connect-src 'self'; img-src 'self' data:; "
                                "form-action 'self'; frame-ancestors 'none'; base-uri 'none'"),
    ("Referrer-Policy", "no-referrer"),
    ("X-Content-Type-Options", "nosniff"),
]
HTML, CSS, JS, JSON = "text/html; charset=utf-8", "text/css; charset=utf-8", "text/javascript; charset=utf-8", "application/json"


def _address(text):
    try:
        address = ipaddress.ip_address(text.strip())
    except ValueError:
        return None
    if getattr(address, "scope_id", None):  # « %… » : un texte libre, qui finirait dans le journal
        return None
    return getattr(address, "ipv4_mapped", None) or address


def client_address(environ):
    """L'adresse du visiteur. Le reverse proxy, sur cette machine, l'ajoute au bout de X-Forwarded-For ; venu d'ailleurs, cet en-tête
    ne vaut rien : chacun s'y choisirait une adresse, et le freinage ne servirait plus."""
    peer = _address(environ["REMOTE_ADDR"])
    if peer.is_loopback:
        return str(_address(environ.get("HTTP_X_FORWARDED_FOR", "").split(",")[-1]) or peer)
    return str(peer)


def _token(environ):
    for part in environ.get("HTTP_COOKIE", "").split(";"):
        name, _, value = part.strip().partition("=")
        if name == COOKIE:
            return value
    return ""


def _body(environ, limit):
    """Le corps de la requête, ou None s'il est trop long."""
    try:
        size = int(environ.get("CONTENT_LENGTH") or 0)
    except ValueError:
        size = 0
    return environ["wsgi.input"].read(size).decode("utf-8", "replace") if 0 <= size <= limit else None


def _cookie(token):
    return "Set-Cookie", f"{COOKIE}={token}; Path=/; Max-Age={SESSION_S}; Secure; HttpOnly; SameSite=Strict"


class App:
    def __init__(self, alarm, access, failures, throttle=None, clock=time.time, orders=None):
        """`failures` : le fichier où chaque mot de passe faux laisse sa ligne, pour fail2ban. `orders` : ce qui les transmet."""
        self._alarm, self._access, self._failures, self._clock, self._orders = alarm, access, failures, clock, orders
        self._throttle = throttle or Throttle()
        self._logins, self._pending = threading.BoundedSemaphore(LOGINS_AT_ONCE), threading.BoundedSemaphore(ORDERS_AT_ONCE)
        self._files = {name: (PAGES / name).read_text(encoding="utf-8") for name in ("login.html", "login.css", "page.html", "page.css", "page.js")}

    def __call__(self, environ, start_response):
        status, kind, body, *headers = self._answer(environ, self._clock())
        body = body.encode()
        start_response(status, [("Content-Type", kind), ("Content-Length", str(len(body))), *headers, *HEADERS])
        return [body]

    def _answer(self, environ, now):
        method, path = environ["REQUEST_METHOD"], environ.get("PATH_INFO", "")
        if (method, path) == ("GET", "/login.css"):
            return "200 OK", CSS, self._files["login.css"]
        if (method, path) == ("POST", "/login"):
            return self._login(environ, now)

        token = _token(environ)
        session = self._access.session(token, now) if token else None
        if not session:
            if method == "GET" and path in ("/", "/login"):
                return self._login_page("200 OK")
            return "401 Unauthorized", JSON, '{"error":"login"}'
        name, renewed = session
        answer = self._private(method, path, environ, now, name)
        return (*answer, _cookie(token)) if renewed else answer  # le téléphone garde le cookie aussi longtemps que nous

    def _private(self, method, path, environ, now, name):
        if (method, path) == ("POST", "/order"):
            return self._order(environ)
        if method != "GET":
            return "404 Not Found", JSON, '{"error":"unknown"}'
        if path == "/":
            return "200 OK", HTML, self._files["page.html"]
        if path in ("/page.css", "/page.js"):
            return "200 OK", CSS if path == "/page.css" else JS, self._files[path[1:]]
        if path == "/login":
            return "303 See Other", HTML, "", ("Location", "/")
        if path == "/state":
            return "200 OK", JSON, json.dumps({**self._alarm.state(now), "access": name})
        if path in ("/history", "/before"):
            asked = dict(urllib.parse.parse_qsl(environ.get("QUERY_STRING", "")))
            try:
                period = {key: int(asked[key][:12]) for key in ("since", "until", "at") if key in asked}
                if path == "/before":
                    return "200 OK", JSON, json.dumps(self._alarm.before(period["at"]))
            except (ValueError, KeyError):
                return "400 Bad Request", JSON, '{"error":"period"}'
            period.pop("at", None)
            return "200 OK", JSON, json.dumps(self._alarm.history(**period))
        return "404 Not Found", JSON, '{"error":"unknown"}'

    def _order(self, environ):
        """Transmet l'ordre et rend le `result` de l'ESP32 ; ou `error`, un par cause : la page dit quoi faire."""
        if not environ.get("HTTP_X_ALARME"):  # un autre site ne peut pas l'ajouter
            return "403 Forbidden", JSON, '{"error":"header"}'
        order = _body(environ, MAX_ORDER)
        if order is None or not ORDER.fullmatch(order):
            return "400 Bad Request", JSON, '{"error":"order"}'
        if not self._pending.acquire(blocking=False):
            return "503 Service Unavailable", JSON, '{"error":"busy"}'
        try:
            result = self._orders.give(order)
        except Unreachable:
            return "503 Service Unavailable", JSON, '{"error":"broker"}'
        finally:
            self._pending.release()
        if result is None:
            return "504 Gateway Timeout", JSON, '{"error":"silent"}'
        return "200 OK", JSON, json.dumps({"result": result})

    def _login_page(self, status, message="", *headers):
        page = self._files["login.html"].replace("<!--message-->", f'<p role="alert">{message}</p>' if message else "")
        return (status, HTML, page, *headers)

    def _login(self, environ, now):
        # Un autre site ne doit pas pouvoir essayer des mots de passe depuis le navigateur de l'occupant, et le faire bannir
        if environ.get("HTTP_SEC_FETCH_SITE", "same-origin") not in ("same-origin", "none"):
            return self._login_page("403 Forbidden", "Connecte-toi depuis cette page.")
        body = _body(environ, MAX_BODY)
        if body is None:
            return self._login_page("413 Content Too Large", "Formulaire trop long.")
        form = dict(urllib.parse.parse_qsl(body))
        name, password = form.get("name", ""), form.get("password", "")
        if not name or not password:
            return self._login_page("400 Bad Request", "Il faut un nom et un mot de passe.")

        if not self._logins.acquire(blocking=False):
            return self._wait(2)
        try:
            address = client_address(environ)
            wait = self._throttle.take(address, now)
            if wait:
                return self._wait(wait)
            token = self._access.login(name, password, now)
            if token:
                self._throttle.give_back(address, now)
                return "303 See Other", HTML, "", ("Location", "/"), _cookie(token)
        finally:
            self._logins.release()
        with open(self._failures, "a", encoding="utf-8") as failures:
            failures.write(f"{time.strftime('%Y-%m-%d %H:%M:%S%z', time.localtime(now))} mot de passe faux depuis {address}\n")
        return self._login_page("401 Unauthorized", "Nom ou mot de passe faux.")

    def _wait(self, seconds):
        return self._login_page("429 Too Many Requests", f"Trop d'essais. Réessaie dans {seconds} s.", ("Retry-After", str(seconds)))
