// T-0014 : la page montre le délai de sortie après l'armement, et mesure chaque compte à rebours sur le délai que donne
// l'ESP32, pas sur 30 s. Faux serveur : /state rend les mêmes champs que HttpServer.cpp.
const http = require('http'); const { chromium } = require('playwright');
const { pageHtml, verifie, fin, horodatage } = require('./commun');
(async () => {
  const html = pageHtml(); const actions = [];
  const etat = { state: 'DISARMED', countdown: 0, entryDelay: 40, exitDelay: 60 };
  const srv = http.createServer((req, res) => {
    if (req.url === '/') { res.setHeader('Content-Type', 'text/html'); return res.end(html); }
    if (req.url === '/state') return res.end(JSON.stringify({ ...etat, time: horodatage(Math.floor(Date.now() / 1000)) }));
    if (req.url.startsWith('/history')) return res.end('[]');
    if (req.method === 'POST') {
      actions.push(req.url);
      if (req.url === '/arm') Object.assign(etat, { state: 'ARMING', countdown: 45 });
      else Object.assign(etat, { state: 'DISARMED', countdown: 0 });
      return res.end('OK');
    }
    res.statusCode = 404; res.end();
  });
  await new Promise(r => srv.listen(0, '127.0.0.1', r));
  const browser = await chromium.launch(); const page = await browser.newPage();
  const texte = t => page.waitForFunction(v => document.getElementById('stxt').textContent === v, t, { timeout: 5000 }).then(() => true, () => false);
  const barre = () => page.$eval('#cdbar', e => e.style.display === 'none' ? null : e.firstElementChild.style.width);
  const change = async e => { Object.assign(etat, e); await page.evaluate(() => pollState()); };
  await page.goto('http://127.0.0.1:' + srv.address().port + '/');
  console.log("Delais d'entree et de sortie (T-0014)");
  await texte('Desarme');
  await page.click('#armbtn');
  verifie(await texte('Armement — Sortez ! (45s)'), "armer : le delai de sortie s'affiche");
  verifie(await barre() === '75%', 'barre : 45 s sur les 60 s du delai de sortie');
  verifie(await page.textContent('#armbtn') === 'DESARMER', 'le bouton propose de desarmer');
  await page.click('#armbtn');
  verifie(await texte('Desarme') && actions.join() === '/arm,/disarm', 'desarmer pendant le delai de sortie');
  await change({ state: 'CALM' });
  verifie(await texte('Arme — Calme') && await barre() === null, 'delai fini : armee, sans compte a rebours');
  await change({ state: 'MOTION', countdown: 10 });
  verifie(await texte('Mouvement — Desarmez ! (10s)') && await barre() === '25%', "barre : 10 s sur les 40 s du delai d'entree");
  await browser.close(); srv.close();
  fin();
})();
