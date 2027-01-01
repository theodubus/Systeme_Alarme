# La séance d'essais sur l'ESP32 réel

Tout ce qui a été fait sans le montage a été vérifié sur ordinateur seulement. Cette séance le vérifie sur le vrai : une
seule fois, dans l'ordre, avec ce guide pour seule aide. À la fin, tu colles la feuille de résultats (§5) dans la
conversation avec l'agent, et tu y joins les journaux de la console : il en tire les mesures lui-même.

Compte environ 1 h 30, et 20 min de plus pour l'essai 8 (estimé, jamais mesuré). Internet est coupé dans le logement pendant les essais 6 et 7. Tu peux
t'arrêter entre deux essais : une feuille à moitié remplie sert déjà.

## 1. Ce qu'il te faut

- **Le montage** : l'ESP32, le capteur de mouvement sur la broche GPIO 34, la LED et sa résistance sur la broche GPIO 4.
  Pas de carte SD : c'est prévu.
- **Un câble USB de données** (certains câbles de charge ne transmettent rien).
- **Un ordinateur** relié à la box, avec git et PlatformIO : l'extension « PlatformIO IDE » de VS Code, ou
  `pip install platformio`.
- **Ton téléphone**, sur le WiFi de la maison, avec un forfait de données mobiles.
- **La box** : sa page d'administration, et sa prise de courant.
- **Pour l'essai 8 seulement**, qui peut attendre un autre jour : un ordinateur sous Linux ou macOS relié à la box, avec
  Mosquitto 2 et Python 3 : `sudo apt install mosquitto mosquitto-clients openssl` sous Debian ou Ubuntu,
  `brew install mosquitto` sous macOS. Le mini PC s'il est sous Linux, sinon celui de la séance. Rien n'y est installé pour de bon.

**Où poser le montage.** L'ESP32 reste branché à l'ordinateur, mais le capteur ne doit pas te voir quand tu es devant
l'écran : tourne-le vers une zone vide. Dans ce guide, « **passer devant** » veut dire passer une fois devant le
capteur, à un mètre environ, puis sortir de son champ ; « **hors du champ** », que rien ne bouge devant lui.

## 2. Préparer

### 2.1 Le code et tes identifiants

Récupère la dernière version de la branche `main` (`git pull`). Si tu n'as plus le dossier, ou si `git pull` échoue :
`git clone https://github.com/theodubus/Alarme`, à un autre emplacement. Ouvre un terminal dans ce dossier ; dans VS
Code, prends celui de PlatformIO (icône PlatformIO, puis « New Terminal »), où la commande `pio` existe toujours.

Deux fichiers contiennent tes identifiants et ne sont jamais envoyés sur GitHub. S'ils existent déjà, vérifie-les ;
sinon, copie le modèle du même nom, qui finit par `.example`, et remplis-le :

- `lib/WiFiServer/WiFiConfig.h` : `WIFI_SSID` et `WIFI_PASSWORD`, le nom et le mot de passe de ton WiFi. L'ESP32 ne voit
  que le WiFi 2,4 GHz.
- `lib/HttpServer/HttpConfig.h` : les mots de passe de la page. Chaque téléphone en tape un la première fois, même à la maison.
  `HTTP_PASSWORD`, l'habituel, ouvre de partout : 12 caractères au moins, et surtout pas `changeme`. `HTTP_LOCAL_PASSWORD`,
  facultatif, est un second, plus simple, qui n'ouvre que depuis le réseau de la maison : 6 caractères au moins, tirés au hasard.
  Un fichier d'avant décembre 2026 n'a pas cette ligne : ajoute-la depuis le modèle, si tu en veux un.

### 2.2 Installer le firmware d'essais

C'est le firmware normal, qui affiche en plus sa mémoire libre et ce que voit le capteur. Branche l'ESP32, puis :

```sh
pio run -e essais -t upload -t monitor
```

La première fois, PlatformIO télécharge ses outils : plusieurs minutes. L'envoi se termine par `[SUCCESS]`, puis la
**console** s'ouvre : ce que l'ESP32 écrit s'y affiche, chaque ligne précédée de l'heure de l'ordinateur, et s'enregistre
dans un fichier du dossier `logs/`. Laisse-la ouverte toute la séance.

- *« pio » introuvable* : utilise le terminal de PlatformIO (§2.1).
- *Il manque openssl* : l'installation s'en sert, la première fois, pour fabriquer le certificat de l'ESP32. Il vient avec git
  sous Windows, avec le système sous macOS ; sous Linux, installe le paquet du même nom.
- *Aucun port trouvé* : change de câble ou de prise USB ; sous Windows, installe le pilote de la puce USB de la carte
  (CP210x ou CH340, c'est écrit dessus).
- *L'envoi reste sur `Connecting...`* : maintiens le bouton BOOT de la carte jusqu'à ce que l'envoi commence.
- *Fermer la console* : Ctrl+C. *La rouvrir* : `pio device monitor -e essais`. L'ouvrir redémarre souvent l'ESP32, comme si
  tu l'avais débranché : attends alors de nouveau `PIR pret`.

### 2.3 Vérifier que tout est en place

Dans la minute, la console doit montrer ces lignes, dans cet ordre ou presque, parmi d'autres et après quelques
caractères illisibles :

```console
[SD] Initialisation...
[SD] Echec initialisation - code …
[WiFi] Connexion en cours (non bloquant)...
Systeme demarre (etat restaure : desarme) - PIR en stabilisation
[WiFi] Connecte ! IP: …
[Serveur] HTTPS demarre sur port 443
[Time] Synchronise: …
PIR pret
```

Sont **normales**, et reviennent toute la séance :

```console
[SD] Reconnexion...
[SD] Echec reconnexion
[SD] Non disponible
[Heap] free=… min=… largest=…
[Pile] detection : … octets jamais utilises
[PIR] actif a … ms
[PIR] repos a … ms
```

Note l'adresse écrite après `[WiFi] Connecte ! IP:` : c'est `<IP>` dans la suite. Sur le téléphone, relié au WiFi, ouvre
`https://<IP>`. Le navigateur prévient que le certificat n'est pas sûr, ce qui est attendu : « Paramètres avancés »,
puis « Continuer ». La page demande un mot de passe. Tapes-en d'abord un faux : elle répond `Mot de passe faux.`, et la console
le dit aussi.

```console
[Serveur] Mot de passe faux, depuis …
```

Tape alors un des deux du §2.1, le simple si tu en as mis un : l'alarme s'affiche, avec le bouton `ARMER`. Si elle montre
`DESARMER`, l'ESP32 a gardé un état d'avant : appuie dessus. Le téléphone reste connecté 180 jours après ta dernière visite,
même si l'ESP32 redémarre : on ne te redemandera rien de toute la séance. Chrome ne propose sans doute pas de retenir ce mot de
passe, parce que le certificat n'est pas reconnu : c'est normal.

- *Il manque les premières lignes* : la console s'est ouverte trop tard. Appuie sur le bouton EN (ou RST) de la carte, qui la
  redémarre.
- *Pas de ligne `[WiFi] Connecte`* : le nom ou le mot de passe du WiFi est faux, ou le réseau n'est qu'en 5 GHz.
- *Le mot de passe simple est refusé, l'habituel accepté* : `<IP>` ne commence pas par 192.168. Écris-le sur la feuille, et
  continue avec l'habituel.
- *La page dit d'attendre* : après cinq essais ratés, elle n'en accepte plus qu'un par minute.

### 2.4 Les durées à connaître

| Ce que c'est | Durée | Dans le code |
| --- | --- | --- |
| Temps pour sortir, après l'armement | 30 s | `EXIT_DELAY_DEFAULT_S = 30` |
| Temps pour désarmer, après un mouvement | 30 s | `ENTRY_DELAY_DEFAULT_S = 30` |
| Capteur ignoré après une mise sous tension, le temps qu'il se stabilise | 60 s | `PIR_WARMUP_MS = 60000` |
| Redémarrage automatique d'un ESP32 figé | 20 s | `WDT_TIMEOUT_S = 20` |
| La page se remet à jour (parfois quelques secondes plus tard) | 3 s | `setInterval(pollState, 3000)` |

La LED tient lieu de sirène : éteinte tout le temps, elle ne clignote qu'en alerte.

## 3. Les essais

### Essai 1 — L'alarme s'ouvre-t-elle depuis Internet ? (5 min)

*Pourquoi en premier : le mot de passe simple ne doit ouvrir que depuis la maison. Si la box faisait passer une visite venue
d'Internet pour un appareil de la maison, il ouvrirait à tout le monde, et il se devine plus vite que l'habituel.*

**Geste**

1. Dans la page d'administration de la box, cherche les redirections de ports (« NAT/PAT », « redirection de ports ») et la
   « DMZ ». Une règle vise-t-elle `<IP>` ? **S'il n'y en a aucune, l'alarme n'est pas joignable depuis Internet : note-le,
   l'essai est fini.** Une règle vers le mini PC ne compte pas.
2. Sinon, note le port externe de la règle et l'adresse IPv4 publique, que la box affiche aussi.
3. Sur le téléphone, coupe le WiFi, reste en données mobiles, et ouvre dans un onglet de **navigation privée**
   `https://<adresse publique>:<port externe>`. Accepte l'avertissement de certificat.
4. Tape le mot de passe simple, si tu en as mis un, puis l'habituel.
5. Remets le WiFi du téléphone.

**Tu dois voir** la page demander un mot de passe, répondre `Mot de passe faux.` au simple, et s'ouvrir avec l'habituel. Une page
qui ne répond pas, même réessayée une minute plus tard, convient aussi : rien n'est exposé.

**À noter** : aucune règle, simple refusé, pas de réponse, simple accepté, ou page ouverte sans mot de passe.

**Sinon** : si le mot de passe simple ouvre, ou si rien n'est demandé, **supprime tout de suite cette règle dans la box**, et ne
la remets pas. Les autres essais n'en ont pas besoin.

### Essai 2 — Combien de temps le capteur reste-t-il actif ? (5 min)

*Pourquoi : après ton dernier mouvement, le capteur continue un moment de signaler. S'il signale encore à la fin du temps
pour sortir, l'alarme croit à une intrusion.*

**Geste** : alarme désarmée, après la ligne `PIR pret`. Reste hors du champ une demi-minute, passe devant, puis reste
hors du champ une demi-minute. Trois fois.

**Tu dois voir**, à chaque passage, ces deux lignes, et la LED toujours éteinte :

```console
[PIR] actif a … ms
[PIR] repos a … ms
```

**À noter** : le plus grand écart entre les deux nombres d'un même passage, en secondes (1000 ms = 1 s).

**Sinon**

- *Jamais `actif`* : le capteur est mal branché (alimentation, masse, ou signal sur GPIO 34). Règle ça avant de continuer.
- *Toujours `actif`, ou des changements sans personne* : un fil débranché, une source de chaleur ou un rideau qui bouge ;
  sinon, note-le.
- *Plus de 20 s* : note-le, il faudra allonger le temps pour sortir. Dans la suite, sors du champ aussitôt après avoir armé.

### Essai 3 — Armer, sortir, désarmer, laisser partir l'alerte (10 min)

**Geste et ce que tu dois voir**

1. Appuie sur `ARMER`, passe devant une fois dans les dix secondes, puis reste hors du champ. La page affiche
   `Armement — Sortez ! (28s)` et décompte. Ton passage ne déclenche rien. Au bout de 30 s, elle affiche `Arme — Calme`.

   ```console
   Systeme arme - 30 s pour sortir
   ```

2. Passe devant. La page affiche `Mouvement — Desarmez ! (28s)`, la LED reste éteinte. Appuie sur `DESARMER` avant la fin :
   la page affiche `Desarme`, et la LED ne s'est jamais allumée.

   ```console
   Mouvement detecte - 30 s avant alerte
   Systeme desarme
   ```

3. Appuie sur `ARMER`, reste hors du champ jusqu'à `Arme — Calme`, passe devant, et **ne désarme pas**. 30 s après ton
   passage, la LED clignote et la page affiche `⚠ ALERTE`. Laisse-la clignoter dix secondes, puis appuie sur `DESARMER` :
   la LED s'éteint, en cinq secondes au plus.

   ```console
   Mouvement detecte - 30 s avant alerte
   !!! ALERTE DECLENCHEE !!!
   Systeme desarme
   ```

4. Compare l'heure en haut de la page à celle du téléphone, et lis la liste du bas, la plus récente en premier :
   `Desarme`, `Alerte`, `Mouvement`, `Arme`, puis, pour le premier tour, `Desarme`, `Calme`, `Mouvement`, `Arme`. Tout en bas,
   `Redémarrage : mise sous tension` : c'est aussi ce qu'affichent l'envoi du firmware et le bouton EN.

**À noter** : le temps entre ton passage et la LED, à la seconde près ; l'écart entre les deux heures ; toute ligne
manquante ou mal datée.

**Sinon**

- *`Mouvement` dès la fin du temps pour sortir, sans repasser devant* : le capteur était encore actif (essai 2). Note-le,
  désarme, et recommence en sortant plus tôt.
- *La LED ne clignote pas, mais la page affiche l'alerte* : la LED est à l'envers ou mal branchée (GPIO 4). Corrige, puis
  recommence le point 3 : les essais suivants en ont besoin.

### Essai 4 — La page se fige, alarme armée (5 min)

*Pourquoi : un appareil qui se connecte à l'ESP32 sans rien dire peut figer sa page. Il doit alors redémarrer seul, sans se
désarmer.*

**Geste**

1. Arme, reste hors du champ jusqu'à `Arme — Calme`, puis **ferme l'onglet** de la page.
2. Dans un second terminal de l'ordinateur, ouvre une connexion muette, sans rien taper ensuite :

   - Linux ou macOS : `nc -v <IP> 443`
   - Windows, dans PowerShell : `$c = New-Object Net.Sockets.TcpClient('<IP>', 443)`

3. Reste hors du champ une minute, en regardant la console.
4. Ferme la connexion (Ctrl+C, ou `$c.Close()` dans PowerShell) et rouvre la page.

**Tu dois voir** la console s'arrêter, puis, environ 20 s après l'ouverture de la connexion, ces lignes parmi d'autres :

```console
E (…) task_wdt: Task watchdog got triggered. The following tasks did not reset the watchdog in time:
E (…) task_wdt:  - loopTask (CPU 1)
Rebooting...
Systeme demarre (etat restaure : arme) - redemarre par le watchdog
```

La page affiche `Arme — Calme`, sans redemander de mot de passe : l'alarme ne s'est pas désarmée. Sa liste n'a plus qu'une ligne,
`Redémarrage : blocage`, à la bonne heure : sans carte SD, un redémarrage efface ce qui le précède. Désarme.

**À noter** : redémarré ou non, toujours armé ou non, mot de passe redemandé ou non, et ce que dit la ligne `Redémarrage`. Le
journal donne les durées.

**Sinon**

- *La connexion est refusée* : vérifie `<IP>`, que la page s'ouvrait juste avant, et recommence.
- *Rien au bout d'une minute, la console défile toujours* : recommence une fois, tous les onglets de la page fermés.
  Toujours rien : note « pas figé ». Fais quand même l'essai 5.
- *La LED clignote* : le capteur a vu un mouvement. Désarme et recommence.
- *`Systeme demarre (etat restaure : desarme)`* : note-le, c'est un vrai défaut.

### Essai 5 — La page se fige pendant une intrusion (8 min)

*Pourquoi : l'alerte doit partir à l'heure même si la page est figée.*

**Geste**

1. Comme à l'essai 4 : arme, attends `Arme — Calme`, ferme l'onglet, ouvre la connexion muette.
2. **Dans les dix secondes, passe devant**, regarde l'heure, et surveille la LED. Laisse la connexion ouverte.
3. Attends le redémarrage dans la console, puis ferme la connexion, rouvre la page, lis la liste, et désarme.

**Tu dois voir**, dans l'ordre :

- 30 s après ton passage, la LED clignote, alors que la console est arrêtée ;
- 20 s plus tard, les mêmes lignes de redémarrage qu'à l'essai 4, mais cette fois avec
  `Systeme demarre (etat restaure : ALERTE)` ;
- la LED reprend en quelques secondes ; la console écrit alors seulement le mouvement et l'alerte ;
- la page affiche `⚠ ALERTE`, et sa liste contient `Mouvement` et `Alerte`, à 30 s d'écart, et `Redémarrage : blocage` 20 s
  après, aux bonnes heures. Les lignes d'avant ont disparu : c'est normal.

```console
Systeme demarre (etat restaure : ALERTE) - redemarre par le watchdog
Mouvement detecte - 30 s avant alerte
!!! ALERTE DECLENCHEE !!!
```

**À noter** : le temps entre ton passage et la LED ; si la LED a repris ; si les deux lignes sont dans la liste.

**Sinon**

- *L'ESP32 redémarre avant que la LED clignote, avec `Systeme demarre (etat restaure : arme)`* : le capteur ne t'a pas vu à
  temps, ce n'est pas un défaut. Ferme la connexion et recommence.
- *Aucun redémarrage, et la LED ne clignote pas 40 s après ton passage*, ou *ni `Mouvement` ni `Alerte` dans la liste à la
  fin* : note-le, ce sont les deux défauts que cet essai cherche.
- *La page ne s'était pas figée à l'essai 4* : l'alerte doit partir quand même, sans redémarrage.

### Essai 6 — Le WiFi tombe (8 min)

*Pourquoi : la détection et l'alerte doivent marcher sans aucun réseau.*

**Geste**

1. Arme et attends `Arme — Calme`.
2. Éteins le WiFi de la box par son bouton. Si elle n'en a pas, débranche-la du courant : sans WiFi, tu ne pourrais plus
   le rallumer depuis ton téléphone.
3. Quand la console écrit la première ligne ci-dessous, passe devant, et attends la LED.
4. Rallume le WiFi. Attends la dernière ligne, rouvre la page, lis la liste, et désarme.

**Tu dois voir** la LED clignoter 30 s après ton passage, puis l'ESP32 se reconnecter seul. La page affiche `⚠ ALERTE`, et
la liste donne la bonne heure au mouvement et à l'alerte.

```console
[WiFi] Deconnecte, reconnexion auto...
Mouvement detecte - 30 s avant alerte
!!! ALERTE DECLENCHEE !!!
[WiFi] Connecte ! IP: …
```

**À noter** : LED ou non ; revenu seul ou non.

**Sinon** : la box est revenue depuis plus de cinq minutes et l'ESP32 ne se reconnecte pas : note-le, puis débranche-le et
rebranche-le. La LED reprendra : c'est voulu, une coupure n'arrête pas une alerte. Désarme depuis la page. Si la
console donne une autre adresse qu'avant, utilise la nouvelle.

### Essai 7 — La panne de courant (15 min)

*Pourquoi : c'est le cas réel. La box et l'ESP32 s'éteignent, l'ESP32 repart le premier, sans réseau et sans connaître
l'heure ; il doit rester armé, ne pas se tromper d'intrusion pendant que son capteur se stabilise, et dater l'alerte
après coup.*

**Geste et ce que tu dois voir**

1. Arme et attends `Arme — Calme`.
2. Débranche la box du courant, puis l'ESP32 : son câble USB, et son autre alimentation s'il en a une. La console affiche
   `Reconnecting to` et attend.
3. Cinq secondes plus tard, rebranche **l'ESP32 seulement**, et reste **hors du champ deux minutes** : le journal mesure
   pendant ce temps la stabilisation du capteur. La console reprend seule. La LED reste éteinte, et la console n'écrit
   pas `Mouvement detecte`. Des lignes `[PIR]` sont normales.

   ```console
   Systeme demarre (etat restaure : arme) - PIR en stabilisation
   PIR pret
   ```

4. Deux minutes après, passe devant, et **note l'heure de ton passage**. 30 s plus tard, la LED clignote.

   ```console
   Mouvement detecte - 30 s avant alerte
   !!! ALERTE DECLENCHEE !!!
   ```

5. **Coupe les données mobiles du téléphone** : sinon, tant que la box n'a pas Internet, il risque de chercher la page
   par le réseau mobile. Rebranche la box. Dès que le téléphone retrouve le WiFi (s'il signale qu'il est sans Internet,
   garde la connexion), recharge la page jusqu'à ce qu'elle réponde. Tant qu'Internet n'est pas revenu, la liste montre
   `Redémarrage : mise sous tension`, `Mouvement` et `Alerte` sans heure : `Heure non synchronisée, il y a 5 min`. Ce moment
   est court ; si tu le rates, ce n'est pas grave.
6. Quand la console écrit la ligne ci-dessous, attends dix secondes et regarde la liste : les trois ont maintenant une heure,
   celle où tu as rebranché l'ESP32, puis celle de ton passage, à quelques secondes près. **Note l'heure affichée de
   `Mouvement`.**

   ```console
   [Time] Synchronise: …
   ```

7. Sans désarmer, débranche l'ESP32, attends cinq secondes, rebranche-le : la LED reprend aussitôt. Attends que la page
   réponde, puis désarme. Remets les données mobiles du téléphone.

**À noter** : toujours armé ou non à l'étape 3 ; un `Mouvement detecte` sans personne, ou non ; les deux heures des étapes 4
et 6 ; `Heure non synchronisée` vu ou non ; la LED de l'étape 7.

**Sinon**

- *La console reprend sans la ligne `Systeme demarre`* : elle est revenue trop tard pour la voir, ce n'est pas un défaut.
  `Mouvement detecte` à l'étape 4 prouvera que l'alarme est restée armée.
- *La console ne reprend pas à l'étape 3* : Ctrl+C, puis `pio device monitor -e essais`. L'ESP32 redémarre sans doute à
  l'ouverture : compte les deux minutes à partir de là, et écris « console rouverte à la main » sur la feuille.
- *`Systeme demarre (etat restaure : desarme)`* : note-le, c'est un vrai défaut. Rebranche la box et passe à l'essai suivant.
- *`Mouvement detecte` sans personne* : note-le, le capteur met plus de 60 s à se stabiliser. L'alerte part 30 s après :
  continue à l'étape 5.
- *Pas d'heure dix minutes après le retour d'Internet* : note-le.

### Essai 8 — L'alarme parle au mini PC (20 min)

*Pourquoi : la page et l'historique iront sur le mini PC. L'alarme doit lui envoyer tout ce qui se passe, lui obéir quand
l'ordre est bien signé, et marcher sans lui. La page du mini PC n'est pas encore de la partie : `serveur/ordre.py` donne ici les
ordres à sa place, et son installation a son propre guide, `serveur/README.md`.*

« L'ordinateur du serveur » est celui qui a Mosquitto. Trouve son adresse dans la maison : `<IP serveur>` (`ip -4 addr` sous
Linux, `ipconfig getifaddr en0` sous macOS).

**Geste et ce que tu dois voir**

1. Sur l'ordinateur du serveur, dans le dossier du code, prépare les secrets :

   ```sh
   serveur/mosquitto/prepare.sh ~/alarme-broker <IP serveur>
   ```

   Ses deux dernières lignes disent `Pour demarrer le broker :`, puis la commande : lance-la, et laisse ce terminal ouvert.
   Si son pare-feu est actif, ouvre le port 8883 pour la maison seulement ; jamais dans la box.
2. Copie `~/alarme-broker/MqttConfig.h` dans le dossier `lib/MqttLink/` de l'ordinateur relié à l'ESP32, à côté du
   modèle `lib/MqttLink/MqttConfig.h.example`. Puis ferme la console et installe de nouveau :

   ```sh
   pio run -e essais -t upload -t monitor
   ```

   Dans la minute, la console écrit :

   ```console
   [Liaison] Connectee au serveur
   ```

3. Dans un second terminal du serveur, suis ce que dit l'alarme : `serveur/ordre.py ~/alarme-broker`. Une ligne
   `alarme/state` arrive aussitôt, puis toutes les 20 s. Chaque ligne commence par une heure : pour un événement, celle où il a
   eu lieu, même s'il arrive plus tard.
4. Dans un troisième, donne un ordre, et sors du champ :

   ```sh
   serveur/ordre.py ~/alarme-broker ARM
   ```

   Il répond `Fait`, et la page de l'ESP32 affiche `Armement — Sortez ! (28s)`. Attends `Arme — Calme`, passe devant,
   puis désarme avec `serveur/ordre.py ~/alarme-broker DISARM` avant la fin des 30 s.

   ```console
   [Liaison] Ordre recu : ARM
   Systeme arme - 30 s pour sortir
   Mouvement detecte - 30 s avant alerte
   [Liaison] Ordre recu : DISARM
   Systeme desarme
   ```

   Le second terminal a montré une ligne `alarme/event` pour chacun : `ALARM_ON`, `MOTION_START`, `MOTION_STOP`,
   `ALARM_OFF`, à la bonne heure.
5. **La page figée n'empêche plus de désarmer.** Arme par la page, attends `Arme — Calme`, ferme l'onglet, ouvre la
   connexion muette de l'essai 4, passe devant, et dans les dix secondes désarme avec `serveur/ordre.py`. Il répond `Fait`,
   et la LED ne s'allume jamais. Ferme la connexion muette ; un redémarrage à ce moment-là, que dit une ligne
   `BOOT_WATCHDOG`, est normal.
6. **Le broker disparaît.** Rouvre la page, arme, attends `Arme — Calme`, puis arrête le broker (Ctrl+C dans le premier
   terminal). Passe devant : la LED clignote 30 s après. Redémarre le broker, par la même commande : le second terminal, resté
   ouvert, montre `MOTION_START` et `ALERT_START`, à l'heure où ils ont eu lieu. Désarme.

   ```console
   [Liaison] Coupee, reconnexion auto...
   [Liaison] Echec : serveur injoignable
   ```

7. **L'ESP32 disparaît.** Débranche-le, et compte : le second terminal doit montrer `alarme/presence offline` en 23 s
   au plus. Rebranche-le : `alarme/presence online`, puis une ligne `alarme/event` avec `BOOT_POWER`, la cause du redémarrage.
8. Pendant deux minutes, ouvre la page sur deux appareils à la fois, liaison connectée. Le journal note la mémoire libre.

**À noter** : à chaque étape, vu ou non ; le temps de l'étape 7 ; un redémarrage que tu n'as pas provoqué.
Dans le journal, l'agent lira la mémoire libre avec la page et la liaison, et la marge de pile de la liaison :

```console
[Pile] liaison : … octets jamais utilises
```

**Sinon**

- *`[Liaison] Echec : serveur injoignable`* : mauvaise adresse, broker arrêté, ou pare-feu.
- *`[Liaison] Echec : certificat du serveur refuse`* ou *`[Liaison] Echec : identifiant ou mot de passe refuse`* : le
  `MqttConfig.h` ne vient pas du même `prepare.sh` que le broker. Copie-le de nouveau et réinstalle.
- *`Pas de reponse de l'ESP32`* : il n'est pas connecté ; regarde la console.
- *`La cle des ordres n'est plus ici : elle est dans les telephones`* : le dossier a été préparé par un code plus ancien, ou la clé en
  a été effacée. Supprime-le, et reprends à l'étape 1.
- *Mosquitto ne lit pas ses fichiers* : ne le lance pas avec `sudo`.
- *Tu veux t'arrêter là* : supprime `lib/MqttLink/MqttConfig.h`, l'alarme redevient celle des essais 1 à 7.

Le dossier `~/alarme-broker` contient la clé qui désarme, dans `~/alarme-broker/cle-des-ordres`, que lit `serveur/ordre.py`, et dans
`~/alarme-broker/MqttConfig.h` : ne le partage pas. Supprime-le quand tu as fini, avec `lib/MqttLink/MqttConfig.h` ; de nouveaux
secrets seront tirés le jour de l'installation.

### Essai 9 — Remettre le firmware normal (5 min)

**Geste** : ferme la console (Ctrl+C), puis :

```sh
pio run -e esp32dev -t upload -t monitor
```

**Tu dois voir** les lignes du §2.3, sans plus aucune ligne `[Heap]`, `[Pile]` ni `[PIR]`. Ouvre la page, arme, désarme.
C'est fini : l'alarme reste désarmée, sauf si tu l'armes.

## 4. Si tu es bloqué

- **La LED clignote et la page ne répond pas.** Débrancher ne l'arrête pas : l'alerte reprend au redémarrage. Ferme la
  console et efface tout avec `pio run -e essais -t erase`, puis refais le §2.2 : l'ESP32 repart désarmé, et la page redemande le
  mot de passe.
- **Autre chose** : arrête-toi là, remplis la feuille jusqu'à ce point, et envoie-la avec les journaux. Ce qui a coincé est
  un résultat.

## 5. La feuille de résultats

À copier dans la conversation, avec les fichiers du dossier `logs/` en pièces jointes. Ils ne contiennent ni mot de passe,
ni nom de réseau : seulement les messages de l'ESP32 et son adresse dans la maison. `git rev-parse --short HEAD` donne la
version.

```text
Séance d'essais du …, version …
1. Internet : aucune règle | simple refusé, habituel accepté | pas de réponse | LE SIMPLE OUVRE | OUVERT SANS MOT DE PASSE
2. Capteur : reste actif … s au plus
3. Armer, alerte : passage pendant la sortie ignoré oui/non ; LED … s après le mouvement ;
   éteinte en cinq secondes au plus après le désarmement oui/non ; écart d'heure … s ; liste complète oui/non
4. Page figée, calme : redémarré oui/non ; toujours armé oui/non ; mot de passe redemandé oui/non ; « Redémarrage : … » dans la liste
5. Page figée, intrusion : LED … s après le mouvement ; LED reprise oui/non ; les deux lignes dans la liste oui/non
6. WiFi coupé : LED oui/non ; reconnecté seul oui/non
7. Panne de courant : toujours armé oui/non ; mouvement sans personne oui/non ; passage à …, affiché … ;
   heure non synchronisée vue oui/non ; LED reprise à l'étape 7 oui/non
8. Mini PC : connecté oui/non ; armé et désarmé par ordre oui/non ; événements reçus, bonnes heures oui/non ;
   désarmé page figée oui/non ; broker arrêté : LED oui/non, événements reçus après oui/non ; absent vu en … s ;
   redémarrage inattendu oui/non
9. Firmware normal remis oui/non
Autre chose de bizarre :
```

## 6. Pour qui modifie le firmware

Ce guide suit le firmware : un lot qui change un comportement, un message ou une durée change l'essai qui le montre, ou en
ajoute un. `tools/verif/essais/verifie_guide.py`, lancé par la CI, refuse un message, un texte de la page ou un réglage cité
ici qui n'est plus dans le code. Les autres faits viennent de sources lues, pas d'un essai : voir son en-tête.
