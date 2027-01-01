# Outils de vérification provisoires

Provisoires : un complément, **pas** la stratégie de test cible, les tests Unity `native` des modules sans Arduino (`test/`).

## Pourquoi ces outils

Dans une session cloud au réseau limité, le registre PlatformIO est bloqué par défaut, donc `pio run` échoue. Il se débloque dans les réglages réseau de
l'environnement, en y autorisant `api.registry.platformio.org`, `api.registry.nm1.platformio.org`, `dl.registry.platformio.org` et `dl.registry.nm1.platformio.org` :
fait le 24 décembre 2026 dans l'environnement de l'humain. PlatformIO essaie d'abord un autre miroir, `dl.registry.piolabs.com`, et s'en passe s'il est refusé, en perdant
du temps. Avec PlatformIO, **préférer `verifie.py`** (plus bas), qui le lance comme la CI.

Ce qui fonctionnait dans ces sessions : téléchargements depuis GitHub (releases, `raw.githubusercontent.com`,
`git clone` de dépôts publics) ; Chromium et Playwright préinstallés (`require('playwright')`).
Les registres pip et npm figuraient dans la liste d'hôtes autorisés (non utilisés).

## `cpp/` — ce que lance l'adaptateur C++ du socle

L'adaptateur (`.socle/adapters/cpp.toml`, protégé : le changer demande l'accord de l'humain) dit au socle quels sont les tests C++ et ce qu'il faut lancer ; la
CI de la copie publique, le dépôt `theodubus/Systeme_Alarme`, le suit à la lettre. Elle ne reçoit que les fichiers que nomme `[public_copy]` dans la politique
(`python3 .socle/socle public-copy files` les liste) ; ce dossier en est : **rien de privé ne s'y écrit**. `outils.sh` installe ce qu'il lui faut ; `verifie.py` lance les tests Unity et la compilation du firmware :

```
tools/verif/cpp/outils.sh                         # une fois, sous Ubuntu ou Debian
python3 tools/verif/cpp/verifie.py tests          # les tests Unity et leur contre-épreuve : PlatformIO s'il répond, sinon g++ (2 s)
python3 tools/verif/cpp/verifie.py firmware       # `pio run`, les deux firmwares ; échoue en le disant si PlatformIO ne répond pas
```

En CI, `verifie.py` exige PlatformIO. Partout, un test écrit sous `test/` et jamais lancé est un échec, comme un test cassé.

| Ce que lançait `.github/workflows/firmware.yml`, à la main seulement depuis janvier 2027 (D-0050) | Étape de l'adaptateur | Écart |
| --- | --- | --- |
| `pio run -e esp32dev`, puis `essais` sans `MqttConfig.h` ; taille et paquets | `build` | la taille et les paquets sont sur la page de l'exécution, dans la copie |
| `pio test -e native`, puis la contre-épreuve | `tests` | la liste des paquets de `native` n'est plus affichée |
| `host-b10/run.sh` | `banc` | aucun |
| `essais/verifie_guide.py` | `guide` | aucun |
| `mqtt/essai.py`, avec les paquets d'Ubuntu 24.04 | `liaison` | mêmes versions, prises sur PyPI ; mbedtls 2.28.8 compilé depuis ses sources ; Mosquitto est celui de la machine |
| `mqtt/essai.py programme programme_tue`, avec des paquets récents | `serveur-debian-13` | aucun |
| `proxy/essai.py`, avec le Caddy d'Ubuntu 24.04 et un récent | `proxy` | le 2.6.2 d'origine, sans les correctifs d'Ubuntu |

Tout tourne sur une seule machine, une étape après l'autre, sous la version d'Ubuntu que GitHub choisit : la 26.04 en décembre 2026, où l'essai MQTT, figé
sur la 24.04 par `firmware.yml`, ne se serait pas compilé. D'où les versions fixées dans `outils.sh`. Cette Ubuntu interdit aussi à Mosquitto, par AppArmor, tout fichier hors de
`/etc/mosquitto` et `/var/lib/mosquitto` : `outils.sh` lui ouvre le dossier des essais. Un conteneur ne le montre pas, il n'applique pas ce profil.

## `esp32-build/` — compilation et édition de liens hors PlatformIO

```
tools/verif/esp32-build/setup.sh                        # une fois ; ≈ 520 Mo mesurés dans $VERIF_DIR après un build (défaut ~/.cache/alarme-verif)
tools/verif/esp32-build/build.sh                        # compile src/ et lib/, lie, affiche la taille
EXEMPLES_SEULEMENT=1 tools/verif/esp32-build/build.sh   # avec les seuls modèles .example (sans identifiants)
VERIF_FLAGS=-DALARME_DEBUG_HEAP tools/verif/esp32-build/build.sh   # le firmware d'essais
```

- Chaîne officielle `xtensa-esp32-elf` esp-2021r2-patch5 (gcc 8.4), cœur arduino-esp32 2.0.17, options tirées
  de son `platform.txt` (carte esp32dev, partition default), SdFat 2.2.3, `fhessel/esp32_https_server`
  (branche master, patchée comme `patch_https_server.py`), `build_flags` de `platformio.ini`.
- Le cœur et les librairies sont compilés une fois puis mis en cache ; le projet est recompilé à chaque appel
  (≈ 20 s), avec avertissements visibles. Code de sortie non nul en cas d'erreur.
- Résultat au 2026-12-22 : OK, flash 95,5 % de la partition app (93,5 % par `pio run`), aucun avertissement du projet.
- **Limites** : ce n'est pas le build PlatformIO. Options du builder PlatformIO, versions exactes des
  librairies (fhessel 1.0.0 du registre contre master GitHub, SdFat `^2.2.0`) et dossier `include/`
  (non passé aux librairies ici) peuvent différer.
  Le binaire produit n'est pas destiné à être flashé.
- Piège rencontré : les `-D…="…"` de `platform.txt` perdent leurs guillemets en passant par le shell ;
  `flags.py` écrit des fichiers de réponse gcc (`@fichier`) pour les conserver.

## `host-b10/` — banc hôte du câblage de `main.cpp`

`tools/verif/host-b10/run.sh` compile avec g++ le vrai `src/main.cpp` et les librairies du projet, sauf le WiFi et le
serveur web, sur un Arduino simulé (`mock/` : horloge, tâches FreeRTOS, PIR, LED, NVS, mémoire RTC, cause de reset, watchdog,
carte SD en écriture). Le WiFi est toujours connecté, l'heure celle que le scénario règle ; le banc atteint le module d'alarme par
`setupServer()`, comme le serveur web. Il joue ces scénarios :
premier démarrage, coupure en étant armé, crash en alerte, reset pendant le délai d'entrée,
reset logiciel, LED éteinte pendant le délai d'entrée même juste après une alerte, LED qui
clignote en alerte et reste éteinte avant, watchdog muet pendant les tours lents mais normaux, boucle figée
redémarrée sans désarmer (watchdog simulé par `mock/esp_task_wdt.h`), carte insérée après le démarrage
et redémarrage pendant la stabilisation du PIR, mouvement et alerte pendant que le serveur web, la carte
ou `setup()` bloquent, `loop()` puis la détection figées pour de bon, journal complet après le redémarrage, ordre et dates
du journal, alerte partie avant l'heure puis datée, redémarrages avant et pendant l'arrivée de l'heure,
heure jamais connue, chaque cause de redémarrage au journal et chez le serveur, délais d'entrée et de sortie, réglés puis gardés après
une coupure, et redémarrage pendant le délai de sortie, valeur NVS invalide. Les autres scénarios
s'arment sans délai de sortie, réglé à 0 dans leur NVS. `serveur.cpp` appelle à part les routes du vrai `HttpServer.cpp`, sans
réseau ni TLS (`mock-http/`) : ce que `/state` rend dans chaque état, ce que `/arm` et `/disarm` exigent, et qui entre : les deux mots de passe, de la maison
et d'Internet, les essais freinés, les sessions après un redémarrage, une coupure et un effacement, avec puis sans mot de passe simple. Chacun est borné à 10 s : un code qui n'atteint
jamais l'état attendu échoue. La copie publique le lance à chaque push.

La machine à états est dans `lib/Alarm`, que les tests Unity (`test/test_alarm/`) couvrent seule ;
ce banc garde ce qu'ils ne voient pas : le câblage de `main.cpp` (stabilisation du PIR selon la cause du reset,
restauration par la NVS, sortie d'alerte sur la broche de la LED). Limite : dépend de la structure de `main.cpp` (`setup`/`loop`, `setupServer()`).

Les tâches y sont des coroutines sur une horloge simulée (`simWait()` dans `driver.cpp`) : la détection tourne à ses
échéances pendant qu'un passage dans le serveur ou un essai de carte bloque `loop()`. Ni la durée des calculs, ni la pile,
ni deux cœurs n'y sont simulés. `concurrence.cpp` complète : deux vrais fils se disputent le module `Alarm` et la
file du journal sous ThreadSanitizer, qui échoue si un accès échappe à leur verrou.

Chaque scénario passe aussi sur le firmware d'essais (`-DALARME_DEBUG_HEAP`), avec un de plus,
`traces-d-essai` : chaque changement du PIR sur la console, à son instant, et le journal inchangé.

Le firmware normal y a la liaison avec le serveur (`mock-mqtt/` : client MQTT et broker simulés), celui d'essais
non. Tous les scénarios tournent donc broker absent ; quatre de plus : broker absent puis revenu, lent puis muet, ordre signé
pendant que `loop()` est figée, événements gardés à travers un redémarrage. La signature y est fausse.

## `mqtt/` — la liaison contre un vrai broker

```
apt-get install mosquitto mosquitto-clients python3-paho-mqtt python3-waitress
tools/verif/mqtt/setup.sh                                    # une fois : sources d'ESP-IDF et de mbedtls, 10 s
tools/verif/mqtt/essai.py [essai…]                           # 1 min ; DETAIL=1 : ce que chacun a vu, si un essai échoue
```

L'ESP32 simulé (`esp32.cpp`) est le vrai `src/main.cpp` avec les vraies sources du client MQTT et du TLS d'ESP-IDF 4.4.7, celles
du SDK, compilées pour Linux avec mbedtls 2.28.8 ; `shim/` remplace FreeRTOS par des fils POSIX. Le broker est un Mosquitto réglé
par `serveur/mosquitto/prepare.sh`, comme le sera celui de l'humain. Essais : ordres vrais, faux, rejoués, retenus, gardés par
le broker ; accusés perdus et réseau coupé plus de 30 s ; ESP32 gelé sans fermer sa connexion ; serveur arrêté puis revenu ;
ESP32 qui plante serveur injoignable, sa mémoire RTC gardée ; broker imposteur, mauvais mot de passe, serveur muet ;
`serveur/ordre.py`. D'autres mettent le vrai serveur du mini PC à la place du serveur joué : `programme`, tué et relancé
pendant que l'alarme parle, puis broker arrêté ; `programme_tue`, tombé entre la réception d'un événement et son accusé, ou sa base qui
refuse ; `programme_commande`, les ordres d'un téléphone par HTTP, vrais, faux, sans réponse, ESP32 ou broker gelé ;
`programme_disque_plein`, un événement refusé sans fin pendant que les ordres passent. `mini_pc` suit l'étape 2 et « Tout retirer » de `serveur/README.md` sur la
machine elle-même, avec son systemd et, sous Ubuntu 26.04, le profil AppArmor qui enferme Mosquitto ; la règle retirée, le même broker ne doit plus
démarrer. Il installe et retire un broker pour de bon : il ne tourne qu'en CI, et se dit « non essayé » ailleurs. Dans la copie
publique, il échoue si la machine n'enferme pas Mosquitto : un verdict vert dit donc que le broker démarre sous ce profil. Ce que ça ne montre pas : le WiFi, les
priorités des tâches, la mémoire libre et la durée du TLS sur l'ESP32.

`essai.py page` va du bouton de la vraie page, dans Chromium, à l'ESP32 simulé : armer, relancer le navigateur, désarmer pendant le délai
d'entrée sans rien redonner, la clé que la page ne peut pas relire, les délais changés, l'ESP32 disparu. Il lui faut node et Playwright, que la CI n'a pas : il ne
tourne qu'à la demande.

`simule.py` lance ce même ESP32 simulé sur le vrai mini PC, en service passager et sans droits, avec les délais du firmware, puis le retire sans trace
(ADR-0013). L'humain s'en sert par `serveur/README.md`, « Sans l'ESP32, ou à distance » ; `../installation/essai.py distance` l'éprouve.

## `proxy/` — le serveur du mini PC derrière un vrai Caddy

`python3 tools/verif/proxy/essai.py [caddy…]` (20 s) laisse 120 requêtes inachevées, sans mot de passe, sur le site que règle
`serveur/Caddyfile` : un téléphone connecté doit garder sa réponse. Sans le réglage, il doit la perdre : c'est la contre-épreuve. La
copie publique l'essaie avec le Caddy d'Ubuntu et un récent ; à relancer avec celui du mini PC.

## `essais/` — le guide de la séance d'essais

`python3 tools/verif/essais/verifie_guide.py` lit `docs/ESSAIS.md` et échoue si un message de console, un texte de la page,
un réglage ou un fichier cité n'est pas dans le code. Ce qui vient d'ailleurs (ESP-IDF, PlatformIO) est dans sa liste
`EXTERNES`, avec la source lue. Il ne juge pas si un essai montre bien ce qu'il dit : cela se relit.

## `web/` — page web dans Chromium

`tools/verif/web/run.sh` sert `lib/HttpServer/page.h`, la page de l'ESP32, avec un faux serveur et vérifie :
- `historique.js` : URL demandée par l'onglet « Auj. », tri de la liste, segments de la timeline ;
- `sans-date.js` : un événement d'avant l'heure en tête de liste, marqué, avec son âge, hors de la frise, quelle
  que soit la période choisie ;
- `delais.js` : le délai de sortie affiché après l'armement, et chaque compte à rebours mesuré sur le délai que
  donne `/state` ;
- `redemarrages.js` : un redémarrage dans la liste avec sa cause, sans effet sur la frise, dans aucun
  onglet, ni sur les comptes ;
- `csrf.js` : le bouton envoie `POST /arm` avec `X-Alarme` ; depuis une autre origine, l'image (GET),
  le `fetch` (bloqué à la requête préalable OPTIONS) et le formulaire POST ne désarment pas.

Ces faux serveurs reproduisent à la main les règles de `HttpServer.cpp`, sans le mot de passe : à mettre à jour si elles changent.
`connexion-esp32.js`, lui, a le vrai serveur web, compilé pour cet ordinateur (`../host-b10/serveur.sh`, qui répond avec `sert`), sur un écran de téléphone :
mot de passe faux, simple, habituel ; ESP32 muet, relancé, effacé ; désarmer sans rien retaper ; essais freinés. `CAPTURE=<fichier>` en garde l'image.

Les pages du mini PC s'essaient avec le vrai serveur derrière un proxy HTTPS (`mini-pc.js`), sur un écran de téléphone :
- `connexion.js` : mot de passe faux, bon, changé ; navigateur et serveur relancés ; formulaire envoyé par un autre site ; essais
  freinés. `CAPTURE=<fichier>` en garde l'image ;
- `alarme.js` : la clé collée, fausse, remplacée ; un ordre périmé refait, refusé, sans réponse ; les délais, leur réglage et son refus ; l'ESP32 absent ou
  muet, le mini PC arrêté ; la frise, les événements perdus, les dates approximatives ; l'historique relu seulement s'il a changé ; la
  session qui expire. `sans-broker.py` y tient le rôle du broker et de l'ESP32. `CAPTURE=<préfixe>` en garde des images ;
- `telephone.js`, lancé par `../mqtt/essai.py page` et par l'essai de l'installation.

## `installation/` — le guide d'installation du mini PC

`python3 tools/verif/installation/essai.py` (2 min) suit `serveur/README.md` dans un conteneur Ubuntu 24.04 neuf où tournent systemd, un
Caddy qui sert un autre site, et fail2ban : il lance chaque bloc `sh` du guide, dans l'ordre, sans rien y ajouter ; seule
l'adresse du dépôt est remplacée par une copie locale, donc il ne dit pas si le clone passe chez l'humain. L'ESP32 simulé et un
téléphone passent ensuite par le résultat ; puis un étranger banni, la maison non, le mini PC redémarré, une mise à jour et son retour.

`essai.py distance` (2 min) suit la partie « Sans l'ESP32, ou à distance » : l'ESP32 simulé compilé et lancé dans le mini PC, armé, réveillé et désarmé par
la page, le mini PC privé de courant en plein essai, puis l'ESP32 simulé retiré. Fichiers, utilisateurs, paquets, services, ports, historique et broker doivent être comme avant. Lancer les deux l'un après l'autre : un réseau
Docker qui apparaît ou disparaît fait abandonner à Chromium la page qu'il charge.

Demande Docker, et `tools/verif/mqtt/setup.sh` pour le premier. Une autre image se donne en dernier. Ce que ça ne montre pas :
un vrai certificat, la box, le pare-feu, AppArmor (un conteneur n'en a pas : l'essai `mini_pc` de `../mqtt/essai.py` s'en charge), une autre distribution (dans les sessions cloud, Debian n'a
pas pu s'essayer, ses paquets y sont bloqués, ni Ubuntu 26.04 : son systemd veut cgroup v2, que ces machines n'ont pas).
