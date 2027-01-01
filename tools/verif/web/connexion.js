// T-0013 : la page de connexion du mini PC, sur un écran de téléphone. Le vrai serveur (serveur/alarme), sans broker, derrière un
// reverse proxy en HTTPS joué ici comme Caddy : l'adresse du visiteur dans X-Forwarded-For.
const { execFileSync } = require('child_process');
const fs = require('fs'); const https = require('https'); const os = require('os'); const path = require('path');
const { verifie, fin } = require('./commun');
const { SERVEUR, ADRESSE, certificat, proxy, portLibre, lance, arrete, telephone, estConnexion: connexion, connecte } = require('./mini-pc');
const MOT = "un mot de passe d'essai";
(async () => {
  const dossier = fs.mkdtempSync(path.join(os.tmpdir(), 'alarme-connexion-')); const donnees = path.join(dossier, 'serveur');
  fs.mkdirSync(donnees); fs.writeFileSync(path.join(donnees, 'serveur.secrets'), 'mot_de_passe=x\n');
  const commande = (args, input) => execFileSync('python3', ['-m', 'alarme', donnees, ...args], { cwd: SERVEUR, input, encoding: 'utf8' });
  const tls = certificat(dossier), port = await portLibre(), { site: SITE, ferme } = await proxy(tls, port);
  let programme;
  const demarre = async () => { programme = await lance(['-m', 'alarme', donnees, 'servir', '--broker', '1', '--http', String(port)]); };
  // Un autre site, ouvert dans le même navigateur, qui envoie le formulaire tout seul
  const tiers = https.createServer(tls, (req, res) => { res.setHeader('Content-Type', 'text/html');
    res.end(`<form id=f method=post action="${SITE}/login"><input name=name value=theo><input name=password value=faux></form><script>f.submit()</script>`); });
  await new Promise(r => tiers.listen(0, '127.0.0.1', r));

  commande(['acces', 'ajouter', 'Theo'], MOT + '\n'); await demarre();
  const plaintes = [];
  const ouvre = async () => { const [navigateur, page] = await telephone(path.join(dossier, 'profil'), plaintes); await page.goto(SITE + '/'); return [navigateur, page]; };
  const entre = (page, mot) => connecte(page, 'Theo', mot);
  const rates = () => { try { return fs.readFileSync(path.join(donnees, 'essais-rates.log'), 'utf8').trim().split('\n'); } catch { return []; } };

  try {
    console.log('Connexion au mini PC (T-0013)');
    let [navigateur, page] = await ouvre();
    verifie(await connexion(page), 'sans session : la page de connexion');
    const mesure = await page.evaluate(() => ({ deborde: document.documentElement.scrollWidth > innerWidth,
      champ: Math.min(...[...document.querySelectorAll('input')].map(e => parseFloat(getComputedStyle(e).fontSize))),
      bouton: document.querySelector('button').getBoundingClientRect(), fond: getComputedStyle(document.body).backgroundColor, haut: innerHeight }));
    verifie(!mesure.deborde && mesure.champ >= 16 && mesure.bouton.height >= 44 && mesure.bouton.bottom < mesure.haut, 'telephone : rien ne deborde, champs et bouton a la taille du doigt');
    verifie(mesure.fond === 'rgb(13, 17, 23)', 'la feuille de style est chargee');
    if (process.env.CAPTURE) await page.screenshot({ path: process.env.CAPTURE });
    await entre(page, 'un mauvais mot de passe');
    verifie(await page.textContent('[role=alert]') === 'Nom ou mot de passe faux.' && await connexion(page), 'mot de passe faux : dit, on peut recommencer');
    verifie(rates().length === 1 && rates()[0].endsWith('mot de passe faux depuis ' + ADRESSE), "sa ligne au journal, avec l'adresse que donne le proxy");
    await page.goto('https://localhost:' + tiers.address().port + '/'); await page.waitForURL(SITE + '/login');
    verifie((await page.textContent('[role=alert]')).includes('depuis cette page') && rates().length === 1, "un autre site envoie le formulaire : refuse, sans ligne au journal");
    await page.goto(SITE + '/'); await entre(page, MOT);
    verifie(page.url() === SITE + '/' && !await connexion(page), 'bon mot de passe : connecte');
    const cookies = await navigateur.cookies();
    verifie(cookies.length === 1 && cookies[0].httpOnly && cookies[0].secure && cookies[0].sameSite === 'Strict' &&
      Math.abs(cookies[0].expires - Date.now() / 1000 - 180 * 86400) < 60, 'le cookie : 180 jours, hors de portee de la page');
    verifie(await page.evaluate(() => fetch('/state').then(r => r.json()).then(e => e.link)) === 'unknown', "l'etat repond a la page");

    await navigateur.close(); await arrete(programme); await demarre(); [navigateur, page] = await ouvre();
    verifie(!await connexion(page), 'navigateur et serveur relances : toujours connecte');
    commande(['acces', 'ajouter', 'theo'], 'un nouveau mot de passe\n'); await page.reload();
    verifie(await connexion(page) && rates().length === 1, 'mot de passe change : la page de connexion revient, sans ligne au journal');
    for (let i = 0; i < 6; i++) await entre(page, 'un mauvais mot de passe');  // cinq en reserve depuis la relance
    verifie(/^Trop d'essais. Réessaie dans \d+ s\.$/.test(await page.textContent('[role=alert]')), 'trop d\'essais : dit combien attendre');
    verifie(plaintes.length === 0, 'rien que la politique de contenu ait bloque');
    await navigateur.close();
  } finally {
    programme.kill('SIGKILL'); ferme(); tiers.close(); fs.rmSync(dossier, { recursive: true, force: true });
  }
  fin();
})();
