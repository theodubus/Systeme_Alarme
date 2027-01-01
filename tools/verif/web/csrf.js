// S5 : la page arme en POST avec l'en-tête X-Alarme ; une page d'une autre origine ne peut pas désarmer.
// Faux serveur appliquant les règles de HttpServer.cpp : POST + X-Alarme sinon 403, tout le reste (OPTIONS compris) 404.
const http = require('http'); const { chromium } = require('playwright');
const { pageHtml, verifie, fin } = require('./commun');
(async () => {
  const html = pageHtml(); let state = 'DISARMED'; const recues = [];
  const esp = http.createServer((req, res) => {
    recues.push(req.method + ' ' + req.url + (req.headers['x-alarme'] ? ' [X-Alarme]' : ''));
    if (req.method === 'GET' && req.url === '/') { res.setHeader('Content-Type', 'text/html'); return res.end(html); }
    if (req.method === 'GET' && req.url === '/state') return res.end(JSON.stringify({ state, countdown: 0, time: '2026-01-01 12:00:00' }));
    if (req.method === 'GET' && req.url.startsWith('/history')) return res.end('[]');
    if (req.method === 'POST' && (req.url === '/arm' || req.url === '/disarm')) {
      if (!req.headers['x-alarme']) { res.statusCode = 403; return res.end('Forbidden'); }
      state = req.url === '/arm' ? 'CALM' : 'DISARMED'; return res.end('OK');
    }
    res.statusCode = 404; res.end('Not found');
  });
  const tiers = http.createServer((req, res) => {
    const cible = 'http://127.0.0.1:' + esp.address().port;
    res.setHeader('Content-Type', 'text/html');
    res.end(`<img src="${cible}/disarm"><form id=f method=POST action="${cible}/disarm"></form>
      <script>fetch("${cible}/disarm",{method:"POST",headers:{"X-Alarme":"1"}}).catch(()=>{});
      setTimeout(()=>document.getElementById("f").submit(),300);</script>`);
  });
  await new Promise(r => esp.listen(0, '127.0.0.1', r)); await new Promise(r => tiers.listen(0, '127.0.0.1', r));
  const browser = await chromium.launch(); const page = await browser.newPage();
  await page.goto('http://127.0.0.1:' + esp.address().port + '/');
  await page.waitForFunction(() => document.getElementById('armbtn').textContent === 'ARMER');
  await page.click('#armbtn');
  await page.waitForFunction(() => document.getElementById('armbtn').textContent === 'DESARMER', null, { timeout: 5000 }).catch(() => {});
  console.log('Anti-CSRF (S5)');
  verifie(state === 'CALM' && recues.includes('POST /arm [X-Alarme]'), 'le bouton ARMER envoie POST /arm avec X-Alarme');
  recues.length = 0;
  const p2 = await browser.newPage();
  await p2.goto('http://localhost:' + tiers.address().port + '/'); await p2.waitForTimeout(1500);   // autre origine
  await browser.close(); esp.close(); tiers.close();
  console.log('  requetes recues depuis l\'autre origine : ' + recues.join(', '));
  verifie(!recues.includes('POST /disarm [X-Alarme]'), 'le fetch avec en-tete est bloque par le navigateur (preflight OPTIONS refuse)');
  verifie(state === 'CALM', 'l\'alarme reste armee (image GET, formulaire POST sans en-tete : refuses)');
  fin();
})();
