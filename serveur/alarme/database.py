"""La base SQLite : les événements, les accès et les sessions, dans un seul fichier."""
import contextlib
import sqlite3
import threading

SCHEMA = """
CREATE TABLE IF NOT EXISTS event (
    seq INTEGER PRIMARY KEY AUTOINCREMENT,  -- ordre d'arrivée
    series TEXT NOT NULL,                   -- l'id de l'ESP32, « série-rang » (ADR-0008)
    rank INTEGER NOT NULL,
    e TEXT NOT NULL,
    t INTEGER NOT NULL,
    approx INTEGER NOT NULL,                -- 1 : date calculée ici, l'ESP32 n'avait pas l'heure
    UNIQUE (series, rank)
);
CREATE TABLE IF NOT EXISTS access (
    name TEXT PRIMARY KEY,
    password TEXT NOT NULL                  -- haché, jamais en clair
);
CREATE TABLE IF NOT EXISTS session (
    token TEXT PRIMARY KEY,                 -- l'empreinte du jeton que garde le téléphone
    access TEXT NOT NULL,
    used INTEGER NOT NULL
);
"""


class Database:
    """Partagée par les fils du serveur ; la commande qui gère les accès ouvre la sienne sur le même fichier."""

    def __init__(self, path):
        self._lock = threading.Lock()
        self._db = sqlite3.connect(path, timeout=10, isolation_level=None, check_same_thread=False)
        # Une écriture finie l'est pour de bon, même si le courant part juste après : l'accusé peut suivre
        self._db.execute("PRAGMA journal_mode=WAL")
        self._db.execute("PRAGMA synchronous=FULL")
        self._db.executescript(SCHEMA)

    def read(self, sql, *values):
        with self._lock:
            return self._db.execute(sql, values).fetchall()

    @contextlib.contextmanager
    def write(self):
        """Tout ce qui s'écrit dedans, ou rien."""
        with self._lock:
            self._db.execute("BEGIN IMMEDIATE")
            try:
                yield self._db
                self._db.execute("COMMIT")
            except BaseException:
                if self._db.in_transaction:
                    self._db.execute("ROLLBACK")
                raise

    def close(self):
        with self._lock:
            self._db.close()
