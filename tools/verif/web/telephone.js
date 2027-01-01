// T-0023 : un téléphone sur la vraie page, au bout de toute la chaîne ; lancé par ../mqtt/essai.py page, qui tient le broker, le serveur et
// l'ESP32 simulé, ou par ../installation/essai.py. Chaque étape ouvre et ferme le navigateur, sur le même profil.
//   telephone.js <port du serveur, ou l'adresse https:// d'un reverse proxy déjà devant> <dossier> <étape>
const fs = require('fs'); const path = require('path');
const { verifie, fin } = require('./commun');
const { certificat, proxy, telephone, estConnexion, connecte } = require('./mini-pc');
const [ou, dossier, etape] = process.argv.slice(2), CLE = process.env.CLE_DES_ORDRES;
(async () => {
  const garde = path.join(dossier, 'site.json');  // la même adresse à chaque étape : le navigateur range la clé par site
  const { site, ferme } = ou.startsWith('https:') ? { site: ou, ferme() {} } : await proxy(certificat(dossier), ou, fs.existsSync(garde) ? JSON.parse(fs.readFileSync(garde)) : 0);
  fs.writeFileSync(garde, new URL(site).port || '0');
  const plaintes = [], demandes = [], debut = Date.now(), [navigateur, page] = await telephone(path.join(dossier, 'profil'), plaintes);
  page.on('request', r => demandes.push(r.url()));
  const devient = (id, voulu, ms = 6000) => page.waitForFunction(([i, v]) => new RegExp(v).test(document.getElementById(i)?.textContent), [id, voulu], { timeout: ms }).then(() => true, () => false);
  try {
    await page.goto(site + '/');
    if (etape === 'arme') {
      verifie(await estConnexion(page), 'un telephone neuf : la connexion'); await connecte(page, process.env.NOM || 'essai', "un mot de passe d'essai");
      await devient('state', 'Désarmée'); await page.fill('#key', CLE); await page.press('#key', 'Enter');
      verifie(await devient('said', "l'alarme la reconnaît"), 'la cle collee : l\'ESP32 la reconnait');
      await page.click('#act'); verifie(await devient('said', '^Fait') && await devient('state', '^Armée$'), 'Armer : la page montre l\'alarme armee');
      verifie(await devient('events', 'Armée'), "et l'armement dans l'historique");
    } else if (etape === 'desarme') {
      verifie(await devient('state', 'Mouvement') && await devient('left', '^\\d+ s$'), `relance : le mouvement et le delai, en ${((Date.now() - debut) / 1000).toFixed(1)} s`);
      verifie(!await page.isVisible('#key'), 'ni mot de passe ni cle a redonner');
      await page.click('#act');
      verifie(await devient('said', '^Fait') && await devient('state', 'Désarmée'), `Desarmer : fait, ${((Date.now() - debut) / 1000).toFixed(1)} s apres avoir ouvert le navigateur`);
      const lue = await page.evaluate(async cle => {
        const refuse = async essai => { try { await essai(); return false; } catch { return true; } };
        const autre = await crypto.subtle.generateKey({ name: 'AES-GCM', length: 256 }, true, ['wrapKey']);
        const gardes = await new Promise(r => { const o = indexedDB.open('alarme'); o.onsuccess = () => { const l = o.result.transaction('key').objectStore('key').getAll(); l.onsuccess = () => r(l.result); }; });
        const ici = [document.documentElement.outerHTML, document.cookie, JSON.stringify({ ...localStorage }), JSON.stringify({ ...sessionStorage }), location.href,
          ...[...document.querySelectorAll('input')].map(i => i.value)].join(' ');
        return { une: gardes.length === 1 && gardes[0] instanceof CryptoKey && !gardes[0].extractable && gardes[0].usages.join() === 'sign', nulle: !ici.toLowerCase().includes(cle),
          refus: await refuse(() => crypto.subtle.exportKey('raw', gardes[0])) && await refuse(() => crypto.subtle.exportKey('jwk', gardes[0])) &&
            await refuse(() => crypto.subtle.wrapKey('raw', gardes[0], autre, { name: 'AES-GCM', iv: new Uint8Array(12) })) };
      }, CLE);
      verifie(lue.une && lue.refus && lue.nulle, 'la cle signe, mais le navigateur refuse de la rendre, et la page ne l\'a nulle part ailleurs');
      verifie(demandes.length > 3 && !demandes.some(u => u.includes(CLE)), "elle n'est dans aucune adresse demandee");
    } else if (etape === 'delais') {
      await devient('state', 'Désarmée'); await page.click('#delays summary'); const montres = await page.textContent('#set');
      verifie(montres === '0 s pour sortir, 10 s pour désarmer', "les delais de l'ESP32 : " + montres);
      const regle = async (sortie, entree) => { await page.fill('#exit', sortie); await page.fill('#entry', entree); await page.click('#delays button'); };
      await regle('60', '45'); verifie(await devient('changed', 'a pris ces délais') && await devient('set', '^60 s pour sortir, 45 s'), 'changes : la page montre les nouveaux');
      await regle('60', '9'); verifie(await devient('changed', 'refuse ces délais') && await devient('set', '^60 s pour sortir, 45 s'), "9 s pour desarmer : l'ESP32 refuse, la page le dit");
    } else if (etape === 'etat') {
      verifie(await devient('state', 'Armée|Désarmée') && await devient('notice', '^$', 20000), 'toujours connecte, l\'alarme est la : ' + await page.textContent('#state'));
    } else {
      verifie(await devient('notice', 'absente'), 'ESP32 disparu : la page le dit'); await page.click('#act');
      verifie(await devient('said', "n'a pas répondu", 9000), 'un ordre reste sans reponse : elle le dit aussi');
    }
    if (process.env.CAPTURE) await page.screenshot({ path: `${process.env.CAPTURE}-${etape}.png`, fullPage: true });
    verifie(plaintes.length === 0, 'rien de bloque, aucune erreur' + plaintes.map(p => ' ; ' + p).join(''));
  } catch (erreur) {
    verifie(false, 'interrompu : ' + erreur);
  }
  await navigateur.close(); ferme(); fin();
})();
