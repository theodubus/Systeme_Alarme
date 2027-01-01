# Côté mini PC

L'ESP32 envoie son état et ses événements à un broker MQTT, Mosquitto, et en reçoit des ordres. Chaque ordre est signé par une clé que seuls
l'ESP32 et les téléphones ont, contre un défi que l'ESP32 vient de tirer : un broker compromis ne peut ni en fabriquer un, ni en rejouer un.
Un programme, `alarme/`, garde les événements et sert la page qui montre l'alarme, l'arme et la désarme.

L'alarme marche sans tout cela : le mini PC arrêté, elle détecte, sonne, et sa propre page reste.

## Installer

Une heure environ, sur un mini PC sous Debian ou Ubuntu où Caddy et fail2ban servent déjà d'autres sites. Il te faut :

- un nom de domaine pour l'alarme, qui pointe chez toi comme ceux des autres sites. Ici, `alarme.exemple.fr` ;
- l'adresse du mini PC dans la maison (`ip -4 addr`), à réserver dans la box pour qu'elle ne change pas. Ici, `192.168.1.50` ;
- l'ordinateur qui sait installer le programme de l'ESP32 (`docs/ESSAIS.md`, §2).

Remplace ces deux valeurs, et `theo` par ton nom, dans les commandes. Elles se lancent sur le mini PC, dans l'ordre.

L'ESP32 n'est pas là, ou tu n'es pas sur place ? Lis d'abord « Sans l'ESP32, ou à distance », plus bas.

### 1. Les paquets, l'utilisateur, le programme

```sh
sudo apt install -y git openssl mosquitto mosquitto-clients python3 python3-paho-mqtt python3-waitress
sudo useradd --system --home-dir /var/lib/alarme --shell /usr/sbin/nologin alarme
sudo git clone --single-branch https://github.com/theodubus/Systeme_Alarme /opt/alarme
```

C'est la copie publique du code : elle se clone sans compte GitHub.

Le programme appartient à root et tourne sous l'utilisateur `alarme`, qui ne peut pas l'écrire : ni une faille du serveur, ni une faille
d'un autre site ne changent la page qui signe les ordres.

Le paquet a aussi démarré un Mosquitto à lui, sur un autre port. Si rien d'autre ne s'en sert, arrête-le :

```sh
sudo systemctl disable --now mosquitto
```

### 2. Le broker

```sh
sudo /opt/alarme/serveur/mosquitto/prepare.sh /var/lib/alarme-broker 192.168.1.50
sudo /opt/alarme/serveur/mosquitto/apparmor.sh ouvre
sudo cp /opt/alarme/serveur/systemd/alarme-broker.service /opt/alarme/serveur/systemd/alarme.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now alarme-broker
```

`prepare.sh` tire les secrets au hasard. `apparmor.sh` laisse Mosquitto lire ce dossier, qu'Ubuntu lui interdit depuis sa version 26.04 ;
ailleurs, il répond qu'il n'y a rien à changer. Si le mini PC passe plus tard à cette version, relance cette ligne : sans elle, le broker ne
démarre plus.

Si le mini PC a un pare-feu, ouvre-y le port 8883 à la maison seulement : avec `ufw`,
`sudo ufw allow from 192.168.1.0/24 to any port 8883 proto tcp`. Ce port ne s'ouvre jamais dans la box.

### 3. Le serveur

La troisième commande demande un mot de passe, de 12 caractères au moins : celui que chaque téléphone tapera une fois. Relancée avec un
autre nom, elle ajoute un accès.

```sh
sudo install -d -o alarme -g alarme -m 700 /var/lib/alarme
sudo install -o alarme -g alarme -m 600 /var/lib/alarme-broker/serveur.secrets /var/lib/alarme/
cd /opt/alarme/serveur && sudo -u alarme python3 -m alarme /var/lib/alarme acces ajouter theo
sudo systemctl enable --now alarme
sleep 3; curl -s http://127.0.0.1:18831/state
```

La dernière répond `{"error":"login"}` : il marche, et n'ouvre qu'à qui s'est connecté. Sinon, `sudo journalctl -u alarme -u alarme-broker`
dit pourquoi.

### 4. Le site, dans Caddy

Le Caddyfile de ce dossier s'ajoute à la fin du tien, sous ton nom de domaine : le second de la commande `sed`. La première garde
l'ancien, qui sert tes autres sites.

```sh
sudo cp /etc/caddy/Caddyfile /etc/caddy/Caddyfile.avant-alarme
sed 's/alarme\.exemple\.fr/alarme.exemple.fr/' /opt/alarme/serveur/Caddyfile | sudo tee -a /etc/caddy/Caddyfile > /dev/null
caddy version
```

**Version 2.6**, celle d'Ubuntu 24.04 : le réglage qui retient les requêtes y porte un autre nom. Ne lance cette ligne que dans ce
cas ; Caddy refuserait sinon le fichier, ou, en 2.7, n'en ferait rien sans le dire :

```sh
caddy version | grep -q '^v\?2\.6\.' && sudo sed -i 's/^\t\trequest_buffers 8KB$/\t\tbuffer_requests\n\t\tmax_buffer_size 8KB/' /etc/caddy/Caddyfile
```

Puis fais-le relire, et recharge-le. S'il se plaint, rien n'a changé : tes sites tournent encore avec l'ancien.

```sh
sudo caddy validate --adapter caddyfile --config /etc/caddy/Caddyfile
sudo systemctl reload caddy
```

Ouvre `https://alarme.exemple.fr` : la page de connexion s'affiche. Ce réglage empêche n'importe qui, sur Internet, de couper les
téléphones de l'alarme ; il ne se voit pas s'il manque. Essaie-le avec ton Caddy, à côté de tes sites, sans y toucher (20 s) :

```sh
python3 /opt/alarme/tools/verif/proxy/essai.py
```

### 5. fail2ban, sans bannir la maison

```sh
sudo cp /opt/alarme/serveur/fail2ban/filtre.conf /etc/fail2ban/filter.d/alarme.conf
sudo cp /opt/alarme/serveur/fail2ban/prison.conf /etc/fail2ban/jail.d/alarme.conf
sudo fail2ban-client reload
sudo fail2ban-client status alarme
```

Une adresse bannie l'est pour tous tes sites, et ferme donc aussi l'alarme. Or tes téléphones sortent de la maison par une seule adresse :
une erreur sur un autre site suffirait à les empêcher de désarmer. Trois précautions :

- **Ne jamais bannir la maison.** Dans `/etc/fail2ban/jail.local`, section `[DEFAULT]`, mets ton réseau et l'adresse publique de ta box
  (IPv4, et le préfixe IPv6 si elle en donne un) : `ignoreip = 127.0.0.1/8 ::1 192.168.1.0/24 <adresse publique>`. Un nom de domaine qui
  suit une adresse changeante marche aussi. Une prison qui a son propre `ignoreip` ne lit pas celui-là : `sudo fail2ban-client get
  <prison> ignoreip` le dit pour chacune.
- **Ne pas faire lire ce site aux autres prisons.** Le bloc de l'alarme n'a pas de ligne `log` : Caddy n'écrit donc pas ses requêtes, et
  tes filtres ne les comptent pas. N'en ajoute pas. Un téléphone dont la session a expiré reçoit un refus ; la page s'arrête au premier,
  mais ton filtre pourrait le compter.
- **Savoir débannir.** `sudo fail2ban-client unban <adresse>`. En attendant, l'alarme se désarme depuis le WiFi, par la page de l'ESP32.

### 6. L'ESP32

Affiche son fichier de réglages, qui contient la clé des ordres : ne l'envoie ni par courriel ni par messagerie.

```sh
sudo cat /var/lib/alarme-broker/MqttConfig.h
```

Mets-le dans `lib/MqttLink/MqttConfig.h`, sur l'ordinateur qui installe le programme de l'ESP32, puis installe :
`pio run -e esp32dev -t upload -t monitor`. Dans la minute, la console écrit `[Liaison] Connectee au serveur`. Sur le mini PC, ceci suit
tout ce que dit l'alarme, jusqu'à Ctrl+C : `sudo /opt/alarme/serveur/ordre.py /var/lib/alarme-broker`.

### 7. Chaque téléphone

Affiche la clé des ordres :

```sh
sudo cat /var/lib/alarme-broker/cle-des-ordres
```

Sur le téléphone, ouvre `https://alarme.exemple.fr`, connecte-toi, laisse-le retenir le mot de passe, et colle la clé. Pour l'y amener,
ouvre une session SSH depuis le téléphone, passe par une note de ton gestionnaire de mots de passe, ou tape-la. La page dit aussitôt si
l'alarme la reconnaît. Vide ensuite le presse-papiers, ajoute la page à l'écran d'accueil, puis arme et désarme une fois.

La navigation privée ne garde rien : le téléphone redemanderait la clé. Effacer les données du navigateur aussi.

### 8. Effacer la clé du mini PC

Une fois collée partout, elle n'a plus rien à y faire : le mini PC est exposé à Internet, et elle désarme.

```sh
sudo rm /var/lib/alarme-broker/cle-des-ordres /var/lib/alarme-broker/MqttConfig.h
```

Il en reste une copie sur l'ordinateur qui installe l'ESP32, dans `lib/MqttLink/MqttConfig.h`, à la ligne `MQTT_ORDER_KEY` : c'est elle
que tu reprendras pour un téléphone de plus. Un téléphone perdu : retire-lui son accès (plus bas) ; si tu doutes encore, tire de
nouveaux secrets : `sudo rm -r /var/lib/alarme-broker`, puis les étapes 2, 3, 6, 7 et 8, en redémarrant `alarme` et `alarme-broker`.

### 9. Fermer la porte de l'ESP32

La page du mini PC marche de partout : l'ESP32 n'a plus à être joignable d'Internet. Dans la box, supprime la redirection de port qui mène
à lui. Vérifie depuis un téléphone sans WiFi : l'ancienne adresse ne répond plus, `https://alarme.exemple.fr` répond. Depuis la maison, la
page de l'ESP32 marche encore : c'est le secours quand le mini PC est en panne.

### 10. Vérifier

- Redémarre le mini PC : une minute après, la page répond, sans se reconnecter. `systemctl status alarme alarme-broker` dit « active ».
- Débranche l'ESP32 : la page le dit absent en moins de 30 s.
- Tes autres sites marchent comme avant.

## Sans l'ESP32, ou à distance

Tout s'installe par SSH, et s'essaie sans l'ESP32 : un ESP32 simulé, son vrai programme lancé sur le mini PC, prend sa place. Rien ne sonne.

**Avant l'étape 1, ne te ferme pas la porte.**

- Ton fail2ban peut bannir l'adresse d'où tu te connectes, SSH compris. `echo $SSH_CONNECTION` la donne, en premier : ajoute-la à `ignoreip`
  dès maintenant, comme à l'étape 5, puis `sudo fail2ban-client reload`. Elle change quand tu changes de réseau : ajoute alors la nouvelle
  avant de commencer. Retire-les une fois l'essai fini.
- Laisse une seconde session SSH ouverte jusqu'à la fin, et vérifie que tu sais entrer autrement : un VPN, ou quelqu'un sur place.
- Le nom de domaine se règle chez celui qui te l'a vendu, comme ceux de tes autres sites, pas sur le mini PC.

**Ce qui change dans les étapes.**

| Étape | Quoi faire |
| --- | --- |
| 1 à 5 | telles quelles |
| 6 | la sauter : l'ESP32 simulé la remplace, avant l'étape 7 |
| 7 | telle quelle |
| 8 | après avoir retiré l'ESP32 simulé. Avant d'effacer, garde le contenu de `MqttConfig.h` dans ton gestionnaire de mots de passe : le vrai ESP32 en aura besoin |
| 9 | la sauter : elle attend le vrai ESP32 |
| 10 | ne redémarre pas le mini PC : s'il ne revient pas, personne n'est là. `sudo systemctl restart alarme-broker alarme` suffit |

**L'ESP32 simulé.** Il se compile sur place, d'une à trois minutes, puis continue même si ta session SSH se ferme. Installer `g++` peut mettre à jour la
bibliothèque C du système (`libc6`) : une mise à jour ordinaire, qui reste.

```sh
sudo apt install -y g++ make
sudo /opt/alarme/tools/verif/mqtt/simule.py demarre
```

Passe à l'étape 7. Quand tu armes, tu as 30 s pour sortir, comme avec le vrai. L'alarme armée, fais-lui voir quelqu'un :

```sh
sudo /opt/alarme/tools/verif/mqtt/simule.py mouvement
```

La page montre le mouvement, et te laisse 30 s pour désarmer ; ensuite, c'est l'alerte. Essaie aussi sans WiFi, et après avoir fermé le
navigateur. `simule.py console` montre ce que l'ESP32 écrit.

Retire-le le jour même : tant qu'il est là, la clé qui désarme est sur le mini PC.

```sh
sudo /opt/alarme/tools/verif/mqtt/simule.py retire
```

Lance-le même si le mini PC a redémarré entre-temps. Il ne laisse rien, ni programme, ni utilisateur, ni événement dans l'historique ; ton accès et la clé restent dans le téléphone. Si `g++` et `make`
n'étaient pas là avant, `sudo apt-get autoremove --purge g++ make` les enlève, après t'avoir montré la liste. Puis fais l'étape 8.

**Quand le vrai ESP32 arrive** : l'étape 6, avec le `MqttConfig.h` que tu as gardé, puis les étapes 9 et 10.

## Ensuite

**Les accès.** Depuis `/opt/alarme/serveur`, `sudo -u alarme python3 -m alarme /var/lib/alarme acces` suivi de `liste`, de
`ajouter <nom>` (ou d'un nom déjà là, pour changer son mot de passe : ses téléphones se reconnectent) ou de `retirer <nom>` (ses
téléphones sont déconnectés).

**Mettre à jour.** La première ligne garde la version en place, et la deuxième les données. Pas de `git pull` : la copie publique n'a pas
d'historique, chaque version y remplace la précédente.

```sh
sudo git -C /opt/alarme tag -f avant
sudo systemctl stop alarme && sudo rm -rf /var/lib/alarme.avant && sudo cp -a /var/lib/alarme /var/lib/alarme.avant
sudo git -C /opt/alarme fetch -q && sudo git -C /opt/alarme reset -q --hard origin/main
sudo cp /opt/alarme/serveur/systemd/alarme-broker.service /opt/alarme/serveur/systemd/alarme.service /etc/systemd/system/
sudo systemctl daemon-reload && sudo systemctl restart alarme
```

**Revenir en arrière**, si la page ne marche plus :

```sh
sudo git -C /opt/alarme reset -q --hard avant
sudo cp /opt/alarme/serveur/systemd/alarme-broker.service /opt/alarme/serveur/systemd/alarme.service /etc/systemd/system/
sudo systemctl daemon-reload && sudo systemctl restart alarme
```

Les données restent ; `/var/lib/alarme.avant` en a la copie d'avant, à remettre, serveur arrêté, si lui aussi se plaint d'elles.

**Tout retirer.** L'alarme continue avec sa page. Arrête les deux services, et reprends à Mosquitto le droit donné à l'étape 2 :

```sh
sudo systemctl disable --now alarme alarme-broker
sudo /opt/alarme/serveur/mosquitto/apparmor.sh ferme
```

Puis enlève le bloc de l'alarme du Caddyfile et `/etc/fail2ban/jail.d/alarme.conf`, recharge les deux, et supprime `/opt/alarme`,
`/var/lib/alarme` et `/var/lib/alarme-broker`.

## Comment c'est fait

Python 3 (essayé de 3.11 à 3.13) et deux paquets de Debian ou d'Ubuntu, `python3-paho-mqtt` et `python3-waitress`. Le dossier de données
contient `serveur.secrets`, le mot de passe que `prepare.sh` donne au serveur pour le broker ; le programme y met sa base, `alarme.sqlite`, et
`essais-rates.log`, une ligne par mot de passe faux, avec l'adresse. Il n'écoute que sur la machine elle-même, port 18831 : un reverse proxy
porte le HTTPS, sans lequel ni la connexion ni la signature ne marchent, transmet l'adresse du visiteur dans `X-Forwarded-For`, et **retient
chaque requête jusqu'à ce qu'elle soit entière**.

| Fichier | Ce qu'il fait |
| --- | --- |
| `alarme/alarm.py` | l'état et la présence, chaque événement une seule fois, les trous dans les rangs |
| `alarme/access.py` | les accès, les sessions, le freinage des essais ratés |
| `alarme/orders.py` | un ordre signé, et la réponse de l'ESP32 à celui-là |
| `alarme/web.py` | les routes |
| `alarme/pages/` | la page de connexion et celle de l'alarme, fichiers fixes |
| `alarme/link.py` | le client MQTT : une connexion pour les événements, une autre pour l'état et les ordres |
| `alarme/database.py` | la base SQLite |
| `mosquitto/` | `prepare.sh`, qui tire les secrets et écrit la configuration du broker, ses modèles, et `apparmor.sh`, qui laisse Mosquitto la lire |
| `systemd/`, `fail2ban/`, `Caddyfile` | ce que l'installation copie |
| `ordre.py` | suit l'alarme depuis un terminal, ou lui donne un ordre tant que `cle-des-ordres` est là |

Sans session, seule la connexion répond ; le reste rend 401.

| Route | Ce qu'elle rend |
| --- | --- |
| `GET /state` | le dernier état, sous les noms de l'ESP32 ; `link` : `online`, `silent` (muet depuis plus d'une minute), `offline` (absent), `unknown` (rien reçu) ; `heard`, quand il a parlé pour la dernière fois ; `last`, le numéro du dernier événement : tant qu'il ne change pas, l'historique non plus ; `access`, qui est connecté |
| `GET /history?since=&until=` | les événements de la période, en secondes depuis 1970, du plus ancien au plus récent : `e`, `t`, `approx` si la date est approximative, `lost` si tant d'événements manquent juste avant |
| `GET /before?at=` | le dernier événement d'avant cet instant qui dise si l'alarme était armée (`e`, `t`), ou `null` : l'état dans lequel une période commence |
| `POST /order` | transmet l'ordre signé, `<ACTION> <défi> <signature>`, et rend le `result` de l'ESP32. Sinon `error` : `silent` (504, pas de réponse en 5 s), `broker` (503, absent), `busy` (503, quatre ordres attendent déjà), `order` (400, mal formé). Exige l'en-tête `X-Alarme` (403 sinon) |
| `POST /login` | la connexion : `name`, `password` |

- La page signe avec le `challenge` d'un état qu'elle vient de demander ; répondu `STALE`, elle refait l'ordre, trois fois au plus.
- `DELAYS <entrée> <sortie>`, en secondes, règle les deux délais ; hors bornes, l'ESP32 répond `BOUNDS` et garde les siens. La page montre ceux
  de `/state` et n'en juge aucun ; les bornes qu'elle écrit sont celles de `lib/Alarm/Alarm.h`, un test le vérifie.
- Collée, la clé s'essaie par un ordre qui n'existe pas, `CHECK` : bien signé, l'ESP32 répond `ACTION` et ne fait rien ; faux, `SIGNATURE`.
- Un événement `BOOT_…` dit que l'ESP32 a redémarré, et pourquoi.
