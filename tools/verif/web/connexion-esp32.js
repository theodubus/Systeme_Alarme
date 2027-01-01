// T-0022 : la connexion à la page de l'ESP32, sur un écran de téléphone. Le vrai serveur web (lib/HttpServer), compilé pour cet
// ordinateur par ../host-b10/serveur.sh, derrière un HTTPS joué ici. Demande g++ et openssl. CAPTURE=<fichier> en garde l'image.
const { execFileSync, spawn } = require('child_process');
const fs = require('fs'); const https = require('https'); const os = require('os'); const path = require('path');
const { verifie, fin } = require('./commun');
const { certificat, telephone, estConnexion } = require('./mini-pc');
const HABITUEL = "l'habituel, é compris", SIMPLE = '274613';  // ../host-b10/mock-http/HttpConfig.h
(async () => {
  const dossier = fs.mkdtempSync(path.join(os.tmpdir(), 'alarme-esp32-')), programme = path.join(dossier, 'serveur');
  execFileSync(path.join(__dirname, '..', 'host-b10', 'serveur.sh'), [programme], { stdio: 'inherit' });
  const esp32 = spawn(programme, ['sert'], { stdio: ['pipe', 'pipe', 'inherit'] });

  // Une ligne par requête, une réponse chacune, dans l'ordre (serveur.cpp, `serve`) ; la console de l'ESP32 passe entre deux
  let recu = Buffer.alloc(0); const attendues = [], console32 = [];
  esp32.stdout.on('data', d => {
    recu = Buffer.concat([recu, d]);
    for (let bout; (bout = recu.indexOf('\n')) >= 0;) {
      const ligne = recu.toString('utf8', 0, bout), [statut, encore, cookie, taille] = ligne.split('\t');
      if (taille === undefined) { console32.push(ligne); recu = recu.subarray(bout + 1); continue; }
      if (recu.length < bout + 1 + +taille) return;
      attendues.shift()({ statut: +statut, encore, cookie, corps: Buffer.from(recu.subarray(bout + 1, bout + 1 + +taille)) });
      recu = recu.subarray(bout + 1 + +taille);
    }
  });
  const demande = (...champs) => new Promise(r => { attendues.push(r); esp32.stdin.write(champs.join('\t') + '\n'); });
  const requetes = [], muet = { oui: false };
  const site = https.createServer(certificat(dossier), async (req, res) => {
    if (muet.oui) return req.destroy();
    const r = await demande(req.method, req.url, 20, req.headers['x-alarme'] || '', req.headers['x-alarme-password'] || '', req.headers.cookie || '');
    requetes.push(`${req.method} ${req.url.split('?')[0]} ${r.statut}`);
    res.statusCode = r.statut; res.setHeader('Content-Type', req.url === '/' ? 'text/html' : 'text/plain');
    if (r.encore) res.setHeader('Retry-After', r.encore);
    if (r.cookie) res.setHeader('Set-Cookie', r.cookie);
    res.end(r.corps);
  });
  await new Promise(r => site.listen(0, '127.0.0.1', r));
  const SITE = 'https://127.0.0.1:' + site.address().port + '/';

  const plaintes = [];
  const ouvre = async () => { const [navigateur, page] = await telephone(path.join(dossier, 'profil'), plaintes); await page.goto(SITE); return [navigateur, page]; };
  const entre = async (page, mot) => { await page.fill('#password', mot); await page.press('#password', 'Enter'); };
  const devient = (page, id, voulu) => page.waitForFunction(([i, v]) => new RegExp(v).test(document.getElementById(i)?.textContent), [id, voulu], { timeout: 6000 }).then(() => true, () => false);

  try {
    console.log("Connexion a la page de l'ESP32 (T-0022)");
    let [navigateur, page] = await ouvre();
    verifie(await estConnexion(page) && await page.locator('#armbtn').count() === 0, 'sans session : la connexion, et rien de l\'alarme');
    const mesure = await page.evaluate(() => ({ deborde: document.documentElement.scrollWidth > innerWidth, haut: innerHeight,
      champ: parseFloat(getComputedStyle(document.getElementById('password')).fontSize), bouton: document.querySelector('button').getBoundingClientRect() }));
    verifie(!mesure.deborde && mesure.champ >= 16 && mesure.bouton.height >= 44 && mesure.bouton.bottom < mesure.haut, 'telephone : rien ne deborde, champ et bouton a la taille du doigt');
    verifie(await page.evaluate(() => document.activeElement.id === 'password'), 'le champ est pret a etre tape');
    if (process.env.CAPTURE) await page.screenshot({ path: process.env.CAPTURE });
    await entre(page, 'un autre');
    verifie(await devient(page, 'said', '^Mot de passe faux\\.$') && await estConnexion(page), 'mot de passe faux : dit, on peut recommencer');
    muet.oui = true; await entre(page, SIMPLE);
    verifie(await devient(page, 'said', 'ne répond pas'), "l'ESP32 ne repond pas : dit aussi"); muet.oui = false;
    await entre(page, SIMPLE);
    verifie(await devient(page, 'stxt', '^Desarme$'), 'le mot de passe simple : la page de l\'alarme');
    const cookies = await navigateur.cookies();
    verifie(cookies.length === 1 && cookies[0].httpOnly && cookies[0].secure && cookies[0].sameSite === 'Strict' &&
      Math.abs(cookies[0].expires - Date.now() / 1000 - 180 * 86400) < 60, 'le cookie : 180 jours, hors de portee de la page');
    await page.click('#armbtn'); verifie(await devient(page, 'stxt', '^Armement'), 'armer');

    await navigateur.close(); await demande('attend', 60000); await demande('redemarre'); requetes.length = 0;
    [navigateur, page] = await ouvre();
    verifie(await devient(page, 'stxt', '^Arme — Calme$'), 'navigateur et ESP32 relances : toujours connecte, alarme armee');
    await page.click('#armbtn');
    verifie(await devient(page, 'stxt', '^Desarme$') && !requetes.some(r => r.includes('/login')), 'desarmer, sans rien retaper');

    await demande('efface'); await page.waitForSelector('#password', { timeout: 6000 }).catch(() => {});
    verifie(await estConnexion(page), 'session perimee : la page montre la connexion d\'elle-meme');
    requetes.length = 0; await page.waitForTimeout(4000);
    verifie(requetes.length === 0, 'et ne demande plus rien');
    await entre(page, HABITUEL);
    verifie(await devient(page, 'stxt', '^Desarme$'), 'l\'habituel, accent et apostrophe compris');
    await demande('efface'); await page.waitForSelector('#password');
    for (let i = 0; i < 6; i++) { await entre(page, 'un autre'); await page.waitForFunction(() => !document.querySelector('button').disabled); }
    verifie(await devient(page, 'said', "^Trop d'essais\\. Réessaie dans \\d+ s\\.$"), 'trop d\'essais : dit combien attendre, ' + await page.textContent('#said'));
    verifie(console32.some(l => l === '[Serveur] Mot de passe faux, depuis 192.168.1.20'), 'chaque essai rate est sur la console de l\'ESP32');
    verifie(plaintes.length === 0, 'aucune erreur dans la page' + plaintes.map(p => ' ; ' + p).join(''));
    await navigateur.close();
  } catch (erreur) {
    verifie(false, 'interrompu : ' + erreur);
  } finally {
    esp32.kill('SIGKILL'); site.close(); fs.rmSync(dossier, { recursive: true, force: true });
  }
  fin();
})();
