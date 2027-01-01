// Le site du mini PC pour les essais de ses pages : un reverse proxy en HTTPS joué ici comme Caddy (l'adresse du visiteur dans
// X-Forwarded-For), le vrai serveur derrière, et un navigateur de téléphone dont le profil reste sur le disque.
// Demande openssl, python3-paho-mqtt et python3-waitress.
const { execFileSync, spawn } = require('child_process');
const fs = require('fs'); const http = require('http'); const https = require('https'); const os = require('os'); const path = require('path');
const { chromium, devices } = require('playwright');
const SERVEUR = path.join(__dirname, '..', '..', '..', 'serveur');
const ADRESSE = '203.0.113.7';

function certificat(dossier) {
  const [cle, cert] = ['cle.pem', 'certificat.pem'].map(f => path.join(dossier, f));
  execFileSync('openssl', ['req', '-x509', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:P-256', '-nodes', '-days', '2', '-subj', '/CN=essai',
    '-keyout', cle, '-out', cert], { stdio: 'ignore' });
  return { key: fs.readFileSync(cle), cert: fs.readFileSync(cert) };
}

// Le proxy vers le serveur local ; `requetes` : ce que le navigateur a demandé, et ce qu'on lui a répondu ; `retards` : par adresse, en ms
async function proxy(tls, port, ecoute = 0) {
  const requetes = [], retards = {};
  const serveur = https.createServer(tls, (req, res) => {
    const requete = { quoi: req.method + ' ' + req.url, statut: 0 }; requetes.push(requete);
    const vers = http.request({ host: '127.0.0.1', port, method: req.method, path: req.url, headers: { ...req.headers, 'x-forwarded-for': ADRESSE } },
      r => { requete.statut = r.statusCode; setTimeout(() => { res.writeHead(r.statusCode, r.headers); r.pipe(res); }, retards[req.url] || 0); });
    vers.on('error', () => { res.statusCode = 502; res.end(); }); req.pipe(vers);
  });
  await new Promise(r => serveur.listen(ecoute, '127.0.0.1', r));
  return { site: 'https://127.0.0.1:' + serveur.address().port, requetes, retards, ferme: () => serveur.close() };
}

const portLibre = () => new Promise(r => { const s = http.createServer().listen(0, '127.0.0.1', () => { const p = s.address().port; s.close(() => r(p)); }); });

// Lance un programme Python du serveur, et rend la main quand il écoute
async function lance(args, options) {
  const programme = spawn('python3', ['-u', ...args], { cwd: SERVEUR, stdio: ['pipe', 'pipe', 'inherit'], ...options });
  await new Promise((r, echec) => { programme.stdout.on('data', d => String(d).includes('Serving on') && r()); programme.on('exit', () => echec(new Error('le serveur s\'arrete'))); });
  return programme;
}
const arrete = programme => new Promise(r => { programme.removeAllListeners('exit'); programme.on('exit', r); programme.kill('SIGKILL'); });

// Fermer le navigateur, puis le rouvrir sur le même profil : ce que fait le téléphone. `plaintes` : ce que la politique de contenu bloque
async function telephone(profil, plaintes) {
  const navigateur = await chromium.launchPersistentContext(profil, { ...devices['Pixel 7'], locale: 'fr-FR', timezoneId: 'Europe/Paris', ignoreHTTPSErrors: true });
  const page = await navigateur.newPage();
  page.on('console', m => /Content Security|Refused/i.test(m.text()) && plaintes.push(m.text())); page.on('pageerror', e => plaintes.push(String(e)));
  return [navigateur, page];
}
const estConnexion = page => page.locator('#password').count().then(n => n === 1);
async function connecte(page, nom, mot) {
  await page.fill('#name', nom); await page.fill('#password', mot);
  await Promise.all([page.waitForEvent('load'), page.click('button')]);
}
module.exports = { SERVEUR, ADRESSE, certificat, proxy, portLibre, lance, arrete, telephone, estConnexion, connecte };
