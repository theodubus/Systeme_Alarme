"""Lance le serveur de l'alarme, ou gère ses accès. Depuis serveur/ :

  python3 -m alarme <dossier> servir                 le serveur, jusqu'à ce qu'on l'arrête
  python3 -m alarme <dossier> acces ajouter <nom>    demande un mot de passe ; un nom déjà là en change, ses téléphones se reconnectent
  python3 -m alarme <dossier> acces retirer <nom>    déconnecte ses téléphones
  python3 -m alarme <dossier> acces liste

<dossier> contient serveur.secrets, écrit par mosquitto/prepare.sh. Le serveur y met sa base, et essais-rates.log pour fail2ban.
"""
import argparse
import getpass
import logging
import os
import sys
from pathlib import Path

from .access import MIN_PASSWORD, Access
from .alarm import Alarm
from .database import Database


def _password():
    if not sys.stdin.isatty():
        return sys.stdin.readline().rstrip("\n")
    password = getpass.getpass(f"Mot de passe ({MIN_PASSWORD} caractères au moins) : ")
    if getpass.getpass("Le même encore : ") != password:
        sys.exit("Les deux diffèrent, rien n'a changé.")
    return password


def _manage(access, action, name):
    if action == "liste":
        print("\n".join(access.names()) or "Aucun accès : personne ne peut se connecter.")
    elif not name:
        sys.exit("Il manque le nom.")
    elif action == "retirer":
        if not access.remove(name):
            sys.exit(f"Aucun accès à ce nom : {name}")
        print("Retiré, ses téléphones sont déconnectés.")
    else:
        try:
            known = access.put(name, _password())
        except ValueError as error:
            sys.exit(f"{error}.")
        print("Mot de passe changé, ses téléphones doivent se reconnecter." if known else "Ajouté.")


def _serve(folder, database, broker, http):
    import waitress

    from .link import Link
    from .web import MAX_BODY, App

    secrets = dict(line.split("=", 1) for line in (folder / "serveur.secrets").read_text().split())
    failures = folder / "essais-rates.log"
    failures.touch()  # sans ce fichier, fail2ban ne démarre plus, et les autres sites du mini PC perdent leur protection
    alarm = Alarm(database)
    link = Link(alarm, broker, secrets["mot_de_passe"])
    link.start()
    # Sur cette machine seulement : le reverse proxy porte le HTTPS. App lit elle-même l'adresse qu'il transmet
    waitress.serve(App(alarm, Access(database), failures, orders=link.orders), host="127.0.0.1", port=http, threads=8, ident=None,
                   max_request_body_size=MAX_BODY, clear_untrusted_proxy_headers=False)


def main(arguments=None):
    parser = argparse.ArgumentParser(prog="python3 -m alarme", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("dossier", type=Path)
    commands = parser.add_subparsers(dest="commande", required=True)
    serve = commands.add_parser("servir")
    serve.add_argument("--broker", type=int, default=18830, metavar="PORT", help="port local du broker (18830)")
    serve.add_argument("--http", type=int, default=18831, metavar="PORT", help="port que lit le reverse proxy (18831)")
    access = commands.add_parser("acces")
    access.add_argument("action", choices=("ajouter", "retirer", "liste"))
    access.add_argument("nom", nargs="?")
    asked = parser.parse_args(arguments)

    logging.basicConfig(level=logging.INFO, format="%(message)s", stream=sys.stdout)
    os.umask(0o077)  # la base dit quand le logement est vide
    if not asked.dossier.is_dir():
        sys.exit(f"Ce dossier n'existe pas : {asked.dossier}")
    database = Database(asked.dossier / "alarme.sqlite")
    try:
        if asked.commande == "servir":
            _serve(asked.dossier, database, asked.broker, asked.http)
        else:
            _manage(Access(database), asked.action, asked.nom)
    finally:
        database.close()


if __name__ == "__main__":
    main()
