// T-0012 : un événement d'avant la synchronisation de l'heure ("t" nul, "age") se voit sans passer pour un événement daté.
// Faux serveur : /history rend ce que HttpServer.cpp rend, le journal puis les événements sans date.
const http = require('http'); const { chromium } = require('playwright');
const { pageHtml, verifie, fin, horodatage } = require('./commun');
(async () => {
  const html = pageHtml(); const now = Math.floor(Date.now() / 1000);
  const ev = (dt, e) => ({ ts: horodatage(now - dt), e, t: now - dt });
  const sansDate = (age, e) => ({ ts: '', e, t: null, age });
  const dates = [ev(5 * 3600, 'ALARM_ON'), ev(4 * 3600, 'ALARM_OFF')];
  const attente = [sansDate(7500, 'ALARM_ON'), sansDate(750, 'MOTION_START'), sansDate(20, 'ALERT_START')];
  let events = dates.concat(attente);
  const srv = http.createServer((req, res) => {
    if (req.url === '/') { res.setHeader('Content-Type', 'text/html'); return res.end(html); }
    if (req.url.startsWith('/state')) return res.end(JSON.stringify({ state: 'ALERT', countdown: 0, time: horodatage(now) }));
    if (req.url.startsWith('/history')) return res.end(JSON.stringify(events));
    res.statusCode = 404; res.end();
  });
  await new Promise(r => srv.listen(0, '127.0.0.1', r));
  const browser = await chromium.launch(); const page = await browser.newPage();
  const lignes = () => page.$$eval('#evcard .ev', els => els.map(e => ({
    quand: e.querySelector('.ev-ts').textContent, marque: !!e.querySelector('.nodate'), quoi: e.querySelector('.badge').textContent })));
  const frise = () => page.$$eval('#tl rect', els => els.slice(2).map(r => r.getAttribute('fill')));
  const attends = n => page.waitForFunction(k => document.querySelectorAll('#evcard .ev').length === k, n, { timeout: 5000 }).catch(() => {});
  await page.goto('http://127.0.0.1:' + srv.address().port + '/'); await attends(5);
  console.log('Evenements sans date (T-0012)');
  const l = await lignes();
  verifie(JSON.stringify(l.slice(0, 3)) === JSON.stringify([
    { quand: 'Heure non synchronisée, il y a 20 s', marque: true, quoi: 'Alerte' },
    { quand: 'Heure non synchronisée, il y a 12 min', marque: true, quoi: 'Mouvement' },
    { quand: 'Heure non synchronisée, il y a 2 h 05', marque: true, quoi: 'Arme' }]), 'en tete de liste, marques, avec leur age');
  verifie(l.length === 5 && l.slice(3).every(x => !x.marque && /^\d{4}-\d\d-\d\d /.test(x.quand)),
    'les evenements dates gardent leur date, sans marque');
  verifie(!(await page.evaluate(() => document.body.innerText)).includes('1970'), 'rien en 1970');
  verifie(JSON.stringify(await frise()) === '["#1a6b3c"]', 'frise : la seule periode datee, ni mouvement ni alerte sans date');
  verifie((await page.textContent('#stats')).replace(/\s+/g, ' ').trim() === '1 mvt1 alert.', 'comptes avec le mouvement et l\'alerte');
  // Une période choisie, même passée, ne cache pas une alerte dont on ne sait pas la date
  await page.fill('#pfrom', '2024-02-01'); await page.fill('#pto', '2024-02-02'); await attends(3);
  verifie((await lignes()).every(x => x.marque) && (await lignes()).length === 3, 'toujours montres, quelle que soit la periode choisie');
  // L'heure arrive : le serveur les rend datés
  events = dates.concat([ev(7500, 'ALARM_ON'), ev(750, 'MOTION_START'), ev(20, 'ALERT_START')]);
  await page.click('.tab.on, .tab'); await attends(5);
  verifie((await lignes()).every(x => !x.marque) && JSON.stringify(await frise()) === JSON.stringify(['#1a6b3c', '#1a6b3c', '#1d4ed8', '#dc2626']),
    'dates, ils perdent la marque et entrent dans la frise');
  await browser.close(); srv.close();
  fin();
})();
