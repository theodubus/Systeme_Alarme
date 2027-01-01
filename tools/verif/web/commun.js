// Outils communs : extrait la page de lib/HttpServer/page.h, résultats des vérifications
const fs = require('fs'); const path = require('path');
const PAGE_H = path.join(__dirname, '..', '..', '..', 'lib', 'HttpServer', 'page.h');
function pageHtml() {
  const s = fs.readFileSync(PAGE_H, 'utf8');
  return s.slice(s.indexOf('R"rawliteral(') + 13, s.indexOf(')rawliteral"'));
}
let echecs = 0;
function verifie(cond, texte) { console.log((cond ? '  OK    ' : '  ECHEC ') + texte); if (!cond) echecs++; }
function fin() { console.log(echecs ? echecs + ' echec(s)' : 'Tout passe'); process.exit(echecs ? 1 : 0); }
const pad = n => ('0' + n).slice(-2);
const jour = d => d.getFullYear() + '-' + pad(d.getMonth() + 1) + '-' + pad(d.getDate());
const horodatage = t => { const d = new Date(t * 1000); return jour(d) + ' ' + pad(d.getHours()) + ':' + pad(d.getMinutes()) + ':' + pad(d.getSeconds()); };
module.exports = { pageHtml, verifie, fin, jour, horodatage };
