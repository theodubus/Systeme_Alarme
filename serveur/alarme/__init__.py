"""Le serveur de l'alarme, sur le mini PC (ADR-0010) : il garde ce que dit l'ESP32 et le montre à qui s'est connecté.

Seuls link.py et __main__.py demandent paho-mqtt et waitress : le reste se teste avec la seule bibliothèque standard.
"""
