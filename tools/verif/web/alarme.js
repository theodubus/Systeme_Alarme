// T-0023 : la page du mini PC, sur un écran de téléphone. Le vrai serveur, sauf le broker et l'ESP32, que joue sans-broker.py :
// chaque état, chaque réponse à un ordre et chaque historique se montrent un par un. Le tout ensemble : ../mqtt/essai.py page.
// CAPTURE=<préfixe> en garde des images.
const { execFileSync } = require('child_process');
const crypto = require('crypto'); const fs = require('fs'); const os = require('os'); const path = require('path');
const { verifie, fin } = require('./commun');
const { SERVEUR, certificat, proxy, portLibre, lance, arrete, telephone, estConnexion, connecte } = require('./mini-pc');
const MOT = "un mot de passe d'essai", CLE = crypto.randomBytes(32).toString('hex'), AUTRE = crypto.randomBytes(32).toString('hex');
const attends = ms => new Promise(r => setTimeout(r, ms));
const jusqua = async (vrai, quoi) => { for (let i = 0; !vrai(); i++) { if (i > 500) throw new Error('attendu en vain : ' + quoi); await attends(10); } };
(async () => {
  const dossier = fs.mkdtempSync(path.join(os.tmpdir(), 'alarme-page-')), donnees = path.join(dossier, 'serveur'), profil = path.join(dossier, 'profil');
  fs.mkdirSync(donnees);
  const acces = mot => execFileSync('python3', ['-m', 'alarme', donnees, 'acces', 'ajouter', 'theo'], { cwd: SERVEUR, input: mot + '\n' });
  acces(MOT);
  const port = await portLibre(), { site, requetes, retards, ferme } = await proxy(certificat(dossier), port), plaintes = [], ordres = [];
  let programme, lus = 0;
  const demarre = async () => {
    programme = await lance([path.join(__dirname, 'sans-broker.py'), donnees, String(port)]);
    programme.stdout.on('data', d => { for (const l of String(d).split('\n')) { if (l.startsWith('ORDRE ')) ordres.push(l.slice(6)); if (l === 'LU') lus++; } });
  };
  const envoie = async (...ligne) => { const avant = lus; programme.stdin.write(JSON.stringify(ligne) + '\n'); await jusqua(() => lus > avant, 'message lu'); };
  const maintenant = () => Math.floor(Date.now() / 1000);
  let rang = 0, defi;
  const evenement = (e, t, de = {}) => envoie('dit', 'event', { id: '0000abcd-' + rang++, e, t, ...de }, false);
  const etat = (state, de = {}, garde = false) => { defi = crypto.randomBytes(16).toString('hex');
    return envoie('dit', 'state', { state, countdown: 0, entryDelay: 30, exitDelay: 20, t: maintenant(), challenge: defi, ...de }, garde); };
  const signature = (texte, cle) => crypto.createHmac('sha256', Buffer.from(cle, 'hex')).update(texte).digest('hex');
  const compte = quoi => requetes.filter(r => r.quoi.startsWith(quoi)).length;

  await demarre();
  let [navigateur, page] = await telephone(profil, plaintes);
  const texte = id => page.textContent('#' + id).then(t => t.replace(/\s/g, ' ')), visible = id => page.isVisible('#' + id);
  const devient = (id, voulu, ms = 5000) => page.waitForFunction(([i, v]) => new RegExp(v).test(document.getElementById(i).textContent), [id, voulu], { timeout: ms }).then(() => true, () => false);
  const image = async nom => process.env.CAPTURE && page.screenshot({ path: `${process.env.CAPTURE}-${nom}.png`, fullPage: true });
  const donne = async (...reponses) => { ordres.length = 0; await envoie('repond', ...reponses); await page.click('#act');
    await page.waitForFunction(() => document.getElementById('act').getAttribute('aria-disabled') === 'false' && document.getElementById('said').textContent, null, { timeout: 12000 });
    await jusqua(() => ordres.length, 'un ordre');  // la page a pu lire la réponse avant que l'ordre ne s'écrive ici
    return texte('said'); };
  const frise = () => page.$$eval('#bands rect', r => r.map(e => [e.getAttribute('class'), Math.round(parseFloat(e.getAttribute('x'))), Math.round(parseFloat(e.getAttribute('width')))]));
  const periode = async nom => { const avant = compte('GET /history'); await page.click(`#periods button:text-is("${nom}")`);
    await jusqua(() => compte('GET /history') > avant, 'historique relu'); await attends(150); };

  try {
    console.log('La page du mini PC (T-0023)');
    await page.goto(site + '/'); await connecte(page, 'theo', MOT);
    verifie(await devient('notice', "n'a encore rien reçu") && await texte('state') === 'État inconnu' && !await visible('act'), 'alarme jamais vue : dit, sans bouton');

    console.log(' La cle');
    await envoie('dit', 'presence', 'online', false); await etat('DISARMED'); await devient('state', 'Désarmée');
    verifie(await visible('key') && !await visible('act'), 'sans cle : la page la demande, sans bouton');
    const colle = async cle => { await page.fill('#key', cle); await page.press('#key', 'Enter'); };
    const cles = () => page.evaluate(() => new Promise(r => { const o = indexedDB.open('alarme'); o.onsuccess = () => {
      const l = o.result.transaction('key').objectStore('key').getAll(); l.onsuccess = () => r(l.result.length); }; }));
    await colle(CLE.slice(1));
    verifie(await devient('said', 'Reçu : 63\\ssignes') && await page.inputValue('#key') === '' && ordres.length === 0, 'cle incomplete : dit, champ vide');
    await envoie('repond', 'SIGNATURE'); await colle(AUTRE);
    verifie(await devient('said', "pas la clé de cette alarme") && await cles() === 0 && await visible('key'), "cle fausse : dite tout de suite, pas gardee, la page en redemande une");
    await envoie('repond', 'ACTION'); ordres.length = 0; await colle('  ' + CLE.toUpperCase() + '\n');
    verifie(await page.inputValue('#key') === '', 'le champ se vide aussitot');
    verifie(await devient('said', "l'alarme la reconnaît") && await cles() === 1 && !await visible('key') && await visible('act'), 'la bonne : gardee, le bouton la remplace');
    verifie(ordres.length === 1 && ordres[0] === `CHECK ${defi} ${signature(`CHECK ${defi}`, CLE)}`, "l'essai de la cle ne demande rien a l'alarme");

    console.log(' Les ordres');
    verifie(await texte('act') === 'Armer', 'desarmee : un bouton, Armer');
    const mesure = await page.evaluate(() => ({ deborde: document.documentElement.scrollWidth > innerWidth, haut: innerHeight,
      boutons: Math.min(...[...document.querySelectorAll('button')].filter(b => b.offsetParent).map(b => b.offsetHeight)), act: document.getElementById('act').getBoundingClientRect() }));
    verifie(!mesure.deborde && mesure.boutons >= 44 && mesure.act.height >= 70 && mesure.act.bottom < mesure.haut * .6, 'telephone : rien ne deborde, le bouton est gros et sans defiler');
    await etat('CALM'); await devient('state', '^Armée$');
    verifie(await texte('act') === 'Désarmer', 'armee : le meme devient Desarmer');
    // Périmé : l'alarme a changé de défi entre-temps ; le nouveau n'arrive qu'après
    const premier = defi; ordres.length = 0; await envoie('repond', 'STALE', 'OK'); await page.click('#act');
    await jusqua(() => ordres.length, 'un ordre');
    await attends(500); verifie(ordres.length === 1, 'perime : la page attend le defi suivant');
    await etat('CALM'); const second = defi; await jusqua(() => ordres.length > 1, 'le meme, refait');
    await etat('DISARMED');
    verifie(await devient('said', '^Fait\\.$') && ordres.length === 2 && ordres[0] === `DISARM ${premier} ${signature(`DISARM ${premier}`, CLE)}` &&
      ordres[1] === `DISARM ${second} ${signature(`DISARM ${second}`, CLE)}`, 'puis refait seule, signe avec lui, et passe');
    verifie(await devient('state', 'Désarmée') && await texte('act') === 'Armer', "l'etat qui en sort est montre");
    const trois = donne('STALE', 'STALE', 'STALE', 'STALE'); await jusqua(() => ordres.length === 1, 'un ordre');
    await etat('DISARMED'); await jusqua(() => ordres.length > 1, 'un second'); await etat('DISARMED');
    verifie((await trois).includes('trop tard') && ordres.length === 3, 'perime trois fois : dit, et la page s\'arrete la');
    for (const [reponse, dit] of [['DISABLED', "n'a pas la clé"], ['ACTION', 'refusé (ACTION)'], [null, "n'a pas répondu"], ['absent', 'broker']]) {
      const said = await donne(reponse);
      verifie(said.includes(dit) && ordres.length === 1 && await page.getAttribute('#said', 'class') === 'bad', `${reponse === null ? 'sans reponse' : reponse} : « ${said} »`);
      if (reponse === null) await image('sans-reponse');
    }
    verifie((await donne('SIGNATURE')).includes('refuse la clé') && await visible('key') && await visible('act') && await cles() === 1, 'cle refusee : dite, a remplacer, et pas effacee');
    await envoie('repond', 'ACTION'); await colle(CLE); await devient('said', 'la reconnaît');
    verifie(!await visible('key'), 'remplacee');
    await page.focus('#act'); ordres.length = 0; await envoie('repond', null); await page.keyboard.press('Enter'); await page.keyboard.press('Enter');
    await devient('said', "n'a pas répondu");
    verifie(ordres.length === 1 && await page.evaluate(() => document.activeElement.id) === 'act', 'au clavier aussi ; deux appuis de suite n\'en font qu\'un');
    const roles = await page.evaluate(() => ['notice', 'shown', 'said'].map(i => document.getElementById(i).getAttribute('role')).join());
    verifie(roles === 'alert,status,status' && await page.getByRole('button', { name: 'Armer' }).count() === 1, "un lecteur d'ecran entend l'etat, les pannes et la reponse");

    console.log(' Les delais');
    await etat('ARMING', { countdown: 20 }); await devient('state', 'Armement');
    const avant = parseInt(await texte('left')); await attends(1200); const apres = parseInt(await texte('left'));
    verifie(avant <= 20 && avant - apres >= 1 && avant - apres <= 2 && (await texte('why')).startsWith('Sors'), `le delai de sortie descend (${avant}, puis ${apres} s)`);
    await etat('MOTION', { countdown: 30 }); await devient('state', 'Mouvement');
    verifie((await texte('why')).includes('Désarme') && await page.getAttribute('#bar', 'max') === '30' && await texte('act') === 'Désarmer', "mouvement : le delai d'entree, et le bouton pour desarmer");
    await image('mouvement');
    await etat('ALERT'); verifie(await devient('state', 'Alerte') && !await visible('wait') && await texte('act') === 'Désarmer', 'alerte');
    await image('alerte');

    console.log(' Le reglage des delais (T-0015)');
    const champs = () => page.$$eval('#exit, #entry', c => c.map(e => e.value).join()), change = async (sortie, entree) => { await page.fill('#exit', String(sortie)); await page.fill('#entry', String(entree)); };
    const regle = async (...reponses) => { ordres.length = 0; await envoie('repond', ...reponses); await page.press('#entry', 'Enter'); };
    await etat('DISARMED'); await devient('state', 'Désarmée');
    verifie(await devient('set', '^20 s pour sortir, 30 s pour désarmer$') && !await visible('exit'), "replie : une ligne, avec les delais de l'ESP32");
    await page.click('#delays summary'); await etat('DISARMED', { exitDelay: 25 }); await devient('set', '^25 s');
    verifie(await champs() === '25,30' && await page.$$eval('#delays summary, #exit, #entry, #delays button', e => e.every(x => x.offsetHeight >= 44)), 'deplie : ils sont dans les champs, et suivent les siens');
    await image('delais');
    await change(60, 45); await etat('DISARMED'); await devient('set', '^20 s');
    verifie(await champs() === '60,45', "un etat qui arrive n'efface pas la saisie");
    await regle('OK'); const pris = defi; await jusqua(() => ordres.length, 'un ordre'); await etat('DISARMED', { exitDelay: 60, entryDelay: 45 });
    verifie(await devient('changed', 'a pris ces délais') && await devient('set', '^60 s pour sortir, 45 s') && ordres.join() === `DELAYS 45 60 ${pris} ${signature(`DELAYS 45 60 ${pris}`, CLE)}`,
      "un ordre signe, l'entree d'abord ; la page montre ce que l'ESP32 en a fait");
    await change(60, 5); await regle('BOUNDS');
    verifie(await devient('changed', 'refuse ces délais') && await page.getAttribute('#changed', 'class') === 'bad' && (await texte('set')).startsWith('60 s pour sortir, 45 s') && await champs() === '60,5',
      `hors bornes, refuse par l'ESP32 : « ${await texte('changed')} »`);
    await image('delais-refuses');
    await page.fill('#entry', ''); verifie(await texte('changed') === '', 'la saisie reprend : la reponse d\'avant s\'efface');
    await regle('OK'); await attends(300); verifie(ordres.length === 0, 'un champ vide : rien ne part');
    await change(60, 50); await page.click('#delays summary'); await page.click('#delays summary');
    verifie(await champs() === '60,45', "refermer oublie la saisie");
    await etat('MOTION', { countdown: 40, exitDelay: 60, entryDelay: 45 }); await devient('state', 'Mouvement');
    await regle(null, 'OK'); await jusqua(() => ordres.length, 'un ordre'); await page.click('#act'); await jusqua(() => ordres.length > 1, 'un second');
    verifie(ordres[1].startsWith('DISARM ') && !(await texte('changed')).includes('répondu'), 'un reglage sans reponse ne retient pas le bouton pour desarmer');
    await etat('DISARMED', { exitDelay: 60, entryDelay: 45 }); verifie(await devient('said', '^Fait') && await devient('changed', "n'a pas répondu"), 'chacun a sa reponse, a sa place');
    await regle('SIGNATURE'); verifie(await devient('changed', 'refuse la clé') && await visible('key'), 'cle refusee : dite, et a remplacer');
    await envoie('repond', 'ACTION'); await colle(CLE); await devient('said', 'la reconnaît'); await page.click('#delays summary');

    console.log(' La liaison');
    await etat('CALM'); await envoie('dit', 'presence', 'offline', false);
    verifie(await devient('notice', 'absente') && (await texte('dated')).startsWith('Dernier état connu, à ') && await visible('act'), 'ESP32 absent : dit, l\'etat est date, le bouton reste');
    await image('absente');
    await donne(null); await etat('ALERT'); await devient('state', 'Alerte');
    verifie(await texte('said') === '', "l'etat change : ce qui etait dit de l'ordre d'avant s'efface"); await etat('CALM');
    await envoie('dit', 'presence', 'online', false); verifie(await devient('notice', '^$') && await texte('dated') === '', 'revenu : le message part');
    await arrete(programme); verifie(await devient('notice', 'Le mini PC ne répond pas') && await texte('state') === 'Armée' && (await texte('dated')) !== '', 'mini PC arrete : dit, sans perdre le dernier etat');
    await page.click('#act'); verifie(await devient('said', "l'ordre n'est pas parti"), 'un ordre a ce moment-la : pas parti, et dit');
    await demarre(); await envoie('dit', 'presence', 'online', true); await etat('CALM', { t: maintenant() - 300 }, true);
    verifie(await devient('notice', 'ne dit plus rien'), 'ESP32 muet depuis cinq minutes : dit');
    await etat('CALM', { challenge: '' }); verifie(await devient('notice', "n'a pas la clé") && !await visible('act'), 'ESP32 sans cle : dit, sans bouton');
    await etat('CALM'); await devient('notice', '^$');

    console.log(' L\'historique');
    const t = maintenant();
    await evenement('BOOT_POWER', t - 9 * 86400); await evenement('ALARM_ON', t - 3 * 86400);
    await devient('title', 'armée 24\\sh\\s00');
    verifie(JSON.stringify(await frise()) === '[["calm",0,100]]' && (await texte('events')).includes('Rien sur cette période'), 'armee trois jours avant : la frise de 24 h est verte de bout en bout');
    await image('armee-avant');
    await evenement('MOTION_START', t - 12 * 3600);
    await devient('title', '1\\smouvement');
    verifie(JSON.stringify((await frise()).map(b => b.slice(0, 2))) === '[["calm",0],["motion",50]]', 'un mouvement douze heures plus tard : bleu au milieu');
    await evenement('MOTION_STOP', t - 12 * 3600 + 20); await evenement('ALARM_OFF', t - 12 * 3600 + 20);
    rang += 3; await evenement('MOTION_START', t - 6 * 3600);
    await evenement('ALERT_START', null, { age: 6 * 3600 - 1800 }); await evenement('ALARM_OFF', t - 3 * 3600); await evenement('BOOT_CRASH', t - 3600);
    verifie(await devient('title', '3\\sévénements perdus'), 'evenements perdus : comptes');
    const liste = await page.$$eval('#events li', l => l.map(e => e.innerText.replace(/\s+/g, ' ')));
    verifie(liste.length === 8 && liste[4].startsWith('3 événements perdus') && liste[3].includes('Mouvement'), 'et a leur place dans la liste');
    verifie(/^vers \d\d:\d\d Alerte Heure approximative/.test(liste[2]), `une date approximative se voit : « ${liste[2]} »`);
    verifie(liste[0].includes('Redémarrage : plantage') && await page.$$eval('#events time', e => e.every(x => !isNaN(Date.parse(x.dateTime)))), 'un redemarrage et sa cause');
    const f = await frise();
    verifie(JSON.stringify(f.map(b => b[0])) === '["calm","motion","calm","unknown","motion","alert"]'.replace('"calm","unknown"', '"unknown"') && f[2][1] === 50 && f[2][2] === 25,
      'sur la frise, inconnu la ou il en manque : ' + f.map(b => b.join(' ')).join(', '));
    await image('historique');
    const lectures = compte('GET /history'), etats = compte('GET /state'); await attends(7000);
    verifie(compte('GET /history') === lectures && compte('GET /state') >= etats + 2, "rien de neuf : l'etat se redemande, pas l'historique");
    await evenement('ALARM_ON', maintenant()); await devient('title', 'armée'); await attends(3500);
    verifie(compte('GET /history') === lectures + 1, 'un evenement : relu une fois');
    await periode('30 jours');
    verifie(compte('GET /history') === lectures + 2 && (await texte('title')).startsWith('30 derniers jours'), 'une autre periode : relu une fois, et le titre dit ce qu\'elle montre');
    await image('trente-jours'); const mois = await frise();
    verifie(mois[0][0] === 'unknown' && mois[0][2] === 90 && mois[1][0] === 'calm', "avant le premier armement connu : inconnu, pas desarmee");
    await periode('Tout'); verifie((await texte('title')).startsWith("Tout l'historique") && (await page.$$("#events li")).length === 11, 'tout');
    await image('tout');

    console.log(' La session');
    // La connexion se fait attendre : la page, encore là, ne doit plus rien demander
    retards['/login'] = 5000; const refus = () => requetes.findIndex(r => r.statut === 401);
    acces('un nouveau mot de passe'); await jusqua(() => refus() >= 0, 'un refus');
    await page.waitForURL(site + '/login'); verifie(await estConnexion(page), "mot de passe change : la page montre d'elle-meme la connexion");
    await attends(4000); const suite = requetes.slice(refus() + 1).map(r => r.quoi);
    verifie(suite.join() === 'GET /login,GET /login.css' && requetes.filter(r => r.statut === 401).length === 1, 'un seul refus, puis plus rien que la connexion : ' + suite.join(', '));
    await connecte(page, 'theo', 'un nouveau mot de passe');
    verifie(await devient('state', 'Armée') && await visible('act') && !await visible('key'), 'reconnecte : la cle est toujours la');
    verifie(plaintes.length === 0, 'rien que la politique de contenu ait bloque, aucune erreur' + plaintes.map(p => ' ; ' + p).join(''));
  } catch (erreur) {
    verifie(false, 'interrompu : ' + erreur);
  } finally {
    await navigateur.close(); programme.removeAllListeners('exit'); programme.kill('SIGKILL'); ferme(); fs.rmSync(dossier, { recursive: true, force: true });
  }
  fin();
})();
