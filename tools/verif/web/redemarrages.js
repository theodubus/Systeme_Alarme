// T-0020 : un redémarrage de l'ESP32 se lit dans la liste avec sa cause, daté ou non, et ne touche ni la frise ni les comptes.
// Faux serveur : /history rend ce que HttpServer.cpp rend, le journal puis les événements sans date.
const http = require('http'); const { chromium } = require('playwright');
const { pageHtml, verifie, fin, horodatage } = require('./commun');
(async () => {
  const html = pageHtml(); const now = Math.floor(Date.now() / 1000);
  const ev = (dt, e) => ({ ts: horodatage(now - dt), e, t: now - dt });
  const alarme = [ev(5 * 3600, 'ALARM_ON'), ev(3 * 3600, 'MOTION_START'), ev(3 * 3600 - 30, 'ALERT_START'), ev(2 * 3600, 'ALARM_OFF')];
  const causes = ['BOOT_BROWNOUT', 'BOOT_WATCHDOG', 'BOOT_CRASH', 'BOOT_SOFTWARE', 'BOOT_OTHER', 'BOOT_INCONNU'];
  let events = alarme;
  const srv = http.createServer((req, res) => {
    if (req.url === '/') { res.setHeader('Content-Type', 'text/html'); return res.end(html); }
    if (req.url.startsWith('/state')) return res.end(JSON.stringify({ state: 'DISARMED', countdown: 0, time: horodatage(now) }));
    if (req.url.startsWith('/history')) return res.end(JSON.stringify(events));
    res.statusCode = 404; res.end();
  });
  await new Promise(r => srv.listen(0, '127.0.0.1', r));
  const browser = await chromium.launch(); const page = await browser.newPage();
  const badges = () => page.$$eval('#evcard .badge', els => els.map(e => e.textContent));
  const attends = n => page.waitForFunction(k => document.querySelectorAll('#evcard .ev').length === k, n, { timeout: 5000 }).catch(() => {});
  const vue = async () => [await page.innerHTML('#tl'), await page.textContent('#stats')];
  await page.goto('http://127.0.0.1:' + srv.address().port + '/'); await attends(4);
  console.log('Redemarrages et leur cause (T-0020)');
  const rects = v => JSON.stringify([(v[0].match(/fill="#[0-9a-f]{6}"/g) || []), v[1]]);
  const sans = rects(await vue());
  events = alarme.concat(causes.map((e, i) => ev(4 * 3600 - i * 60, e)), [{ ts: '', e: 'BOOT_POWER', t: null, age: 5 }]);
  await page.click('.tab.on'); await attends(11);
  verifie(JSON.stringify(await badges()) === JSON.stringify(['Redémarrage : mise sous tension', 'Desarme', 'Alerte', 'Mouvement',
    'Redémarrage : cause inconnue', 'Redémarrage : cause inconnue', 'Redémarrage : logiciel', 'Redémarrage : plantage', 'Redémarrage : blocage',
    'Redémarrage : baisse de tension', 'Arme']), 'chaque redemarrage dans la liste, a sa place, avec sa cause ; sans date, en tete');
  verifie((await page.textContent('#evcard .ev-ts')) === 'Heure non synchronisée, il y a 5 s', 'sans date : marque comme les autres');
  verifie(rects(await vue()) === sans, 'frise et comptes inchanges');
  // Premier de la liste, comme après tout démarrage : il ne décide ni d'où part la frise, ni de sa date de gauche.
  // Une minute sépare deux relevés au plus : à un pixel près
  const frise = async () => [await page.$$eval('#tl rect', els => els.slice(2).map(r => [+r.getAttribute('x'), +r.getAttribute('width')])),
    await page.textContent('#tleft'), await page.textContent('#stats')];
  const pareil = (a, b) => a[1] === b[1] && a[2] === b[2] && a[0].length === b[0].length && a[0].length > 0 &&
    a[0].every((r, i) => Math.abs(r[0] - b[0][i][0]) <= 1 && Math.abs(r[1] - b[0][i][1]) <= 1);
  const vieux = [ev(20 * 86400, 'BOOT_WATCHDOG')];
  const periodes = { 'onglet « Tout »': () => page.click('.tab:nth-of-type(4)'),
    'jusqu\'à une date, sans début': () => page.fill('#pto', horodatage(now).slice(0, 10)) };
  for (const [nom, choisit] of Object.entries(periodes)) {
    events = alarme; await choisit(); await attends(4); const avant = await frise();
    events = vieux.concat(alarme); await page.click('.tab.on, .tab'); await choisit(); await attends(5);
    verifie(pareil(await frise(), avant) && (await badges()).pop() === 'Redémarrage : blocage', nom + ' : meme frise, un redemarrage vingt jours avant');
  }
  await browser.close(); srv.close();
  fin();
})();
