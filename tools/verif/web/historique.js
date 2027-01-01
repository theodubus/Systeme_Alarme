// B6 / B8 : onglet « Auj. » (un jour de plus demandé) et historique reçu dans le désordre (tri par t).
// Faux serveur : /state et /history ; vérifie l'URL demandée, l'ordre de la liste et les segments de la timeline.
const http = require('http'); const { chromium } = require('playwright');
const { pageHtml, verifie, fin, jour, horodatage } = require('./commun');
(async () => {
  const html = pageHtml(); const now = Math.floor(Date.now() / 1000);
  const ev = (dt, e) => ({ ts: horodatage(now - dt), e, t: now - dt });
  // Ordre volontairement non chronologique (lecture SD désordonnée)
  const events = [ev(3600, 'ALARM_ON'), ev(4 * 3600, 'ALARM_OFF'), ev(10 * 3600, 'ALARM_ON'), ev(5 * 3600, 'MOTION_START')];
  const urls = [];
  const srv = http.createServer((req, res) => {
    if (req.url === '/') { res.setHeader('Content-Type', 'text/html'); return res.end(html); }
    if (req.url.startsWith('/state')) return res.end(JSON.stringify({ state: 'CALM', countdown: 0, time: horodatage(now) }));
    if (req.url.startsWith('/history')) { urls.push(req.url); return res.end(JSON.stringify(events)); }
    res.statusCode = 404; res.end();
  });
  await new Promise(r => srv.listen(0, '127.0.0.1', r));
  const browser = await chromium.launch(); const page = await browser.newPage();
  await page.goto('http://127.0.0.1:' + srv.address().port + '/');
  await page.waitForFunction(() => document.querySelectorAll('#evcard .ev').length > 0);
  const lignes = await page.$$eval('#evcard .ev .ev-ts', els => els.map(e => e.textContent));
  const couleurs = await page.$$eval('#tl rect', els => els.slice(2).map(r => r.getAttribute('fill')));
  await browser.close(); srv.close();
  const hier = new Date(); hier.setDate(hier.getDate() - 1);
  console.log('Historique (B6, B8)');
  verifie(urls[0] === '/history?from=' + jour(hier) + '&to=' + jour(new Date()), 'onglet Auj. : demande depuis la veille (' + urls[0] + ')');
  verifie(lignes.length === 4 && lignes.every((l, i) => i === 0 || lignes[i - 1] >= l), 'liste triee du plus recent au plus ancien');
  verifie(JSON.stringify(couleurs) === JSON.stringify(['#1a6b3c', '#1d4ed8', '#1a6b3c']),
    'timeline : arme (-10 h a -4 h) avec mouvement (-5 h a -4 h), puis arme depuis -1 h');
  fin();
})();
