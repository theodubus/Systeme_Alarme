// La page de l'alarme (ADR-0010) : elle montre ce que dit le mini PC, et signe les ordres avec la clé que garde ce navigateur.
// Rien de reçu ne s'écrit en HTML : textContent partout.
'use strict';

const $ = id => document.getElementById(id);
const sleep = ms => new Promise(done => setTimeout(done, ms));
const seconds = () => Date.now() / 1000;
const plural = (n, word) => `${n}\u00a0${word}${n > 1 ? 's' : ''}`;
const say = (element, text) => { if (element.textContent !== text) element.textContent = text; };  // un lecteur d'écran relit ce qui est réécrit
const make = (tag, name, text) => { const element = document.createElement(tag); element.className = name; element.textContent = text; return element; };
const format = options => { const f = new Intl.DateTimeFormat('fr-FR', options); return t => f.format(new Date(t * 1000)); };
const clock = format({ hour: '2-digit', minute: '2-digit', second: '2-digit' }), minutes = format({ hour: '2-digit', minute: '2-digit' });
const dayName = format({ weekday: 'long', day: 'numeric', month: 'long' }), dayYear = format({ day: 'numeric', month: 'long', year: 'numeric' });
const isToday = t => new Date(t * 1000).toDateString() === new Date().toDateString();
const when = t => (isToday(t) ? '' : `le ${dayYear(t)} `) + `à ${minutes(t)}`;

// --- Le mini PC ---

let gone = false;  // session expirée, en route vers la connexion : plus une requête, que fail2ban pourrait compter comme un refus

/** Rend `status`, 0 si le mini PC ne répond pas, et `data`. Ne revient pas si la session a expiré. */
async function ask(path, options) {
  let status = 0, data = null;
  if (!gone) {
    try {
      const answer = await fetch(path, { ...options, signal: AbortSignal.timeout(10000) });
      status = answer.status;
      if (status !== 401) data = await answer.json();
    } catch { /* réseau coupé, ou page d'erreur du proxy : `data` reste nul */ }
  }
  if (gone || status === 401) {
    if (!gone) location.replace('/login');
    gone = true;
    return new Promise(() => {});
  }
  return { status, data };
}

// --- L'état ---

const STATES = {
  DISARMED: ['Désarmée'], ARMING: ['Armement', 'Sors : armée dans', 'exitDelay'], CALM: ['Armée'],
  MOTION: ['Mouvement détecté', 'Désarme : alerte dans', 'entryDelay'], ALERT: ['Alerte !'],
};
let state = null, reached = false, receivedAt = 0, turns = 0, shownTurn = 0;

/** Demande l'état, l'affiche et le rend ; null si le mini PC ne répond pas. */
async function refresh() {
  const turn = ++turns, { status, data } = await ask('/state'), got = status === 200 ? data : null;
  if (turn > shownTurn) {  // une réponse en retard n'efface pas la suivante
    shownTurn = turn;
    reached = got !== null;
    if (got) [state, receivedAt] = [got, performance.now()];
    showState();
  }
  return got;
}

const live = () => reached && state !== null && state.link === 'online';
const left = () => live() && STATES[state.state]?.[1] ? Math.max(0, Math.ceil(state.countdown - (performance.now() - receivedAt) / 1000)) : null;

function trouble() {
  const orders = 'Les ordres ne lui parviennent sans doute pas. Chez toi, il reste la page de l\'ESP32.';
  if (!reached) return 'Le mini PC ne répond pas. La page réessaie toute seule.';
  if (state.link === 'unknown') return 'Le mini PC n\'a encore rien reçu de l\'alarme : elle n\'est pas branchée, ou pas reliée à lui.';
  if (state.link === 'offline') return `L'alarme est absente : plus de courant, ou plus de réseau. ${orders}`;
  if (state.link === 'silent') return `L'alarme ne dit plus rien depuis plus d'une minute. ${orders}`;
  if (state.challenge === '') return 'L\'alarme n\'accepte aucun ordre : son programme n\'a pas la clé.';
  return '';
}

function showState() {
  const known = state && state.state, code = known || '';
  say($('notice'), trouble());
  say($('dated'), known && !live() ? `Dernier état connu${state.heard ? ', ' + when(state.heard) : ''}` : '');
  say($('state'), known ? STATES[code]?.[0] || code : 'État inconnu');
  $('now').className = `${code.toLowerCase()} ${live() ? '' : 'old'}`;
  const act = $('act'), disarm = code !== 'DISARMED';
  act.hidden = !key || !known || !state.challenge;
  act.className = disarm ? 'disarm' : '';
  act.setAttribute('aria-disabled', busy);  // et non disabled, qui ferait perdre sa place au clavier
  say(act, busy ? 'Envoi…' : disarm ? 'Désarmer' : 'Armer');
  $('keyform').hidden = !keyRead || (key && !replacing);
  $('rekey').hidden = !key;
  say($('access'), state?.access ? `Connecté : ${state.access}` : '');
  $('delays').hidden = act.hidden;
  if (known) showDelays();
  if (!busy && saidIn !== situation()) tell('');  // ce qui a été dit d'un ordre ne vaut plus
  tick();
}

function tick() {
  const n = left();
  $('wait').hidden = n === null;
  if (n === null) return;
  const [, why, delay] = STATES[state.state];
  say($('why'), why);
  say($('left'), `${n} s`);
  $('bar').max = Math.max(1, state[delay]);
  $('bar').value = n;
}

// --- La clé et les ordres ---

let key = null, keyRead = false, replacing = false, busy = false;

function vault(mode) {
  return new Promise((resolve, reject) => {
    const opening = indexedDB.open('alarme');
    opening.onupgradeneeded = () => opening.result.createObjectStore('key');
    opening.onerror = () => reject(opening.error);
    opening.onsuccess = () => resolve(opening.result.transaction('key', mode));
  });
}

async function readKey() {
  const transaction = await vault('readonly'), reading = transaction.objectStore('key').get('orders');
  await new Promise((resolve, reject) => { transaction.oncomplete = resolve; transaction.onabort = () => reject(transaction.error); });
  return reading.result || null;
}

async function keepKey(kept) {
  const transaction = await vault('readwrite');
  transaction.objectStore('key').put(kept, 'orders');
  await new Promise((resolve, reject) => { transaction.oncomplete = resolve; transaction.onabort = () => reject(transaction.error); });
  await navigator.storage?.persist?.();  // demande au navigateur de ne pas l'effacer s'il manque de place
}

/** Un état dont le défi n'a pas servi : après un ordre, le suivant met un instant à arriver. */
async function freshState(used) {
  let got = await refresh();
  for (let i = 0; i < 10 && got && got.challenge === used; i++) {
    await sleep(200);
    got = await refresh();
  }
  return got;
}

/** Signe et envoie un ordre ; périmé, le refait. Rend le résultat de l'ESP32, ou ce qui a manqué en chemin. */
async function order(action, signer) {
  let used = null;
  for (let attempt = 0; attempt < 3; attempt++) {
    const current = await freshState(used);
    if (!current) return 'unsent';
    if (!current.challenge) return current.state ? 'DISABLED' : 'unheard';
    used = current.challenge;
    const text = `${action} ${used}`, mac = new Uint8Array(await crypto.subtle.sign('HMAC', signer, new TextEncoder().encode(text)));
    const signature = Array.from(mac, byte => byte.toString(16).padStart(2, '0')).join('');
    const { status, data } = await ask('/order', { method: 'POST', headers: { 'X-Alarme': '1' }, body: `${text} ${signature}` });
    if (status !== 200 || !data) return data?.error || (status ? `HTTP ${status}` : 'lost');
    if (data.result === 'OK') await freshState(used);  // montre l'état qui en sort avant de rendre le bouton
    if (data.result !== 'STALE') return data.result;
  }
  return 'STALE';
}

const OUTCOMES = {
  OK: 'Fait.',
  STALE: 'L\'ordre est arrivé trop tard, trois fois de suite. Réessaie.',
  SIGNATURE: 'L\'alarme refuse la clé de ce téléphone. Colle la bonne sous « Clé des ordres ».',
  BOUNDS: 'L\'alarme refuse ces délais, et garde les siens : de 0 à 120 s pour sortir, de 10 à 120 s pour désarmer.',
  DISABLED: 'L\'alarme n\'accepte aucun ordre : son programme n\'a pas la clé.',
  silent: 'L\'alarme n\'a pas répondu : l\'ordre n\'est sans doute pas passé. Regarde l\'état ; chez toi, il reste la page de l\'ESP32.',
  broker: 'Le mini PC ne joint pas son broker : l\'ordre n\'est pas parti.',
  busy: 'Trop d\'ordres attendent déjà une réponse. Réessaie dans quelques secondes.',
  unsigned: 'Ce navigateur n\'a pas pu signer l\'ordre. Recharge la page.',
  unsent: 'Le mini PC ne répond pas : l\'ordre n\'est pas parti.',
  unheard: 'Le mini PC n\'a encore rien reçu de l\'alarme : l\'ordre n\'est pas parti.',
  lost: 'Le mini PC n\'a pas répondu : l\'ordre est peut-être passé. Regarde l\'état.',
};
const outcomeText = code => OUTCOMES[code] || `L'ordre est refusé (${code}).`;

const situation = () => `${state?.state} ${live()}`;
let saidIn = '';

const write = (id, text, bad) => { $(id).className = bad ? 'bad' : ''; say($(id), text); };

function tell(text, bad) {
  saidIn = situation();
  write('said', text, bad);
}

async function act() {
  if (busy) return;
  busy = true;
  tell('');
  const action = state.state === 'DISARMED' ? 'ARM' : 'DISARM';
  showState();
  const outcome = await order(action, key).catch(() => 'unsigned');
  busy = false;
  if (outcome === 'SIGNATURE') replacing = true;
  showState();
  tell(outcomeText(outcome), outcome !== 'OK');
}

async function pasteKey(event) {
  event.preventDefault();
  if (busy) return;
  const typed = $('key').value.replace(/\s/g, '').toLowerCase();
  $('key').value = '';
  if (!/^[0-9a-f]{64}$/.test(typed)) return tell(`Ce n'est pas la clé : elle a 64 signes, de 0 à 9 et de a à f. Reçu : ${plural(typed.length, 'signe')}.`, true);
  busy = true;
  tell('Vérification…');
  const bytes = Uint8Array.from(typed.match(/../g), pair => parseInt(pair, 16));
  const pasted = await crypto.subtle.importKey('raw', bytes, { name: 'HMAC', hash: 'SHA-256' }, false, ['sign']);  // false : plus jamais relisible
  // Un ordre qui n'existe pas : bien signé, l'ESP32 répond ACTION et ne fait rien. Une clé fausse se voit ici, pas le jour de désarmer
  const outcome = await order('CHECK', pasted).catch(() => 'unsigned');
  busy = false;
  if (outcome === 'SIGNATURE') {
    showState();
    return tell('Ce n\'est pas la clé de cette alarme. Rien n\'est gardé ; colle la bonne.', true);
  }
  [key, replacing] = [pasted, false];
  const checked = outcome === 'ACTION' ? 'l\'alarme la reconnaît.' : `mais pas vérifiée. ${outcomeText(outcome)}`;
  let kept = 'Clé gardée';
  try { await keepKey(pasted); } catch { kept = 'Ce navigateur refuse de garder la clé (navigation privée ?), il faudra la recoller. Pour l\'instant'; }
  showState();
  tell(`${kept} : ${checked}`, outcome !== 'ACTION' || kept !== 'Clé gardée');
  $('act').focus();
}

// --- Les délais ---

let adjusting = false, edited = false;  // `edited` : l'occupant a changé un champ, l'état qui arrive ne l'efface pas

/** Ceux de l'ESP32, qui les garde et les borne : la page n'en a pas à elle. */
function showDelays() {
  say($('set'), `${state.exitDelay} s pour sortir, ${state.entryDelay} s pour désarmer`);
  for (const [id, value] of [['exit', state.exitDelay], ['entry', state.entryDelay]]) {
    $(id).readOnly = adjusting;
    if (!edited && $(id).value !== String(value)) $(id).value = value;
  }
}

/** À part de `busy` : le bouton pour désarmer reste libre pendant ce temps. */
async function adjust(event) {
  event.preventDefault();
  if (adjusting) return;
  adjusting = edited = true;
  write('changed', 'Envoi…');
  showDelays();
  const outcome = await order(`DELAYS ${$('entry').valueAsNumber} ${$('exit').valueAsNumber}`, key).catch(() => 'unsigned');
  adjusting = false;
  if (outcome === 'OK') edited = false;
  if (outcome === 'SIGNATURE') replacing = true;
  showState();
  write('changed', outcome === 'OK' ? 'L\'alarme a pris ces délais.' : outcomeText(outcome), outcome !== 'OK');
}

// --- L'historique ---

const LEAVES = { ALARM_ON: 'calm', MOTION_START: 'motion', MOTION_STOP: 'calm', ALERT_START: 'alert', ALARM_OFF: 'off' };
const EVENTS = { ALARM_ON: 'Armée', MOTION_START: 'Mouvement', MOTION_STOP: 'Alerte évitée', ALERT_START: 'Alerte', ALARM_OFF: 'Désarmée' };
const CAUSES = { POWER: 'mise sous tension', BROWNOUT: 'baisse de tension', WATCHDOG: 'blocage', CRASH: 'plantage', SOFTWARE: 'logiciel' };
const BANDS = { calm: 'Armée', motion: 'Mouvement', alert: 'Alerte', off: 'Désarmée', unknown: 'Inconnu' };
const TITLES = { 1: '24 dernières heures', 7: '7 derniers jours', 30: '30 derniers jours', 0: 'Tout l\'historique' };
const PAGE = 100;
let days = 1, loaded = '', reading = 0, before = null, events = [], drawnAt = 0, listed = PAGE;

/** Ne relit que si un événement est arrivé ou si la période a changé (B7). */
async function loadHistory() {
  const wanted = `${days} ${state.last}`;
  if (wanted === loaded) return;
  loaded = wanted;
  const turn = ++reading, since = days ? Math.floor(seconds()) - days * 86400 : 0;
  const earlier = days ? await ask(`/before?at=${since}`) : { status: 200, data: null };
  const { status, data } = await ask(`/history?since=${since}`);
  if (turn !== reading) return;  // une autre période a été demandée entre-temps
  if (earlier.status !== 200 || status !== 200 || !data) {
    loaded = '';  // au prochain tour
    say($('title'), 'L\'historique n\'a pas pu être lu. La page réessaie.');
    return;
  }
  [before, events] = [earlier.data, data];
  showHistory();
}

/** Les états successifs de l'alarme. Inconnus : avant le premier événement gardé, et là où il en manque. */
function bands(from, to) {
  const found = [];
  let kind = 'unknown', start = -Infinity, last = -Infinity;
  const turn = (next, t) => { found.push({ kind, from: Math.max(start, from), to: Math.min(t, to) }); [kind, start] = [next, t]; };
  for (const event of before ? [before, ...events] : events) {
    if (event.lost) turn('unknown', last);
    if (LEAVES[event.e]) turn(LEAVES[event.e], event.t);  // un redémarrage ne change pas l'état
    last = event.t;
  }
  turn('', to);
  return found.filter(band => band.to > band.from);
}

function ticks(from, to) {
  const found = [], at = new Date(from * 1000), day = format({ day: '2-digit', month: '2-digit' }), short = format({ weekday: 'short', day: 'numeric' });
  if (!days) return [1, 3, 5].map(i => from + (to - from) * i / 6).map(t => [t, to - from < 86400 ? minutes(t) : format({ dateStyle: 'short' })(t)]);
  at.setHours(0, 0, 0, 0);
  const step = () => days === 1 ? at.setHours(at.getHours() + 6) : at.setDate(at.getDate() + (days === 7 ? 1 : 5));
  for (step(); at / 1000 < to; step()) if (at / 1000 > from) found.push([at / 1000, (days === 1 ? minutes : days === 7 ? short : day)(at / 1000)]);
  return found;
}

function duration(s) {
  if (s < 3600) return `${Math.round(s / 60)}\u00a0min`;
  if (s < 2 * 86400) return `${Math.floor(s / 3600)}\u00a0h\u00a0${String(Math.floor(s % 3600 / 60)).padStart(2, '0')}`;
  return `${Math.floor(s / 86400)}\u00a0j\u00a0${Math.floor(s % 86400 / 3600)}\u00a0h`;
}

function showHistory() {
  const now = Math.max(seconds(), ...events.slice(-1).map(e => e.t)), from = days ? now - days * 86400 : events.length ? events[0].t : now - 3600;
  const inside = events.filter(e => e.t >= from), count = name => inside.filter(e => e.e === name).length;
  const lost = inside.reduce((sum, e) => sum + (e.lost || 0), 0), shapes = bands(from, now), percent = t => `${(t - from) / (now - from) * 100}%`;
  drawnAt = seconds();

  const armed = shapes.reduce((sum, band) => sum + (['calm', 'motion', 'alert'].includes(band.kind) ? band.to - band.from : 0), 0);
  const known = shapes.some(band => band.kind !== 'unknown'), counts = [['MOTION_START', 'mouvement'], ['ALERT_START', 'alerte']].filter(([name]) => count(name));
  const summary = `${TITLES[days]} : ` + [armed ? `armée ${duration(armed)}` : known ? 'désarmée' : 'état inconnu', ...counts.map(([name, word]) => plural(count(name), word)),
    ...(lost ? [plural(lost, 'événement') + (lost > 1 ? ' perdus' : ' perdu')] : [])].join(', ');
  say($('title'), summary);
  $('line').setAttribute('aria-label', `Frise. ${summary}`);

  const svg = (tag, attributes) => { const element = document.createElementNS('http://www.w3.org/2000/svg', tag);
    for (const [name, value] of Object.entries(attributes)) element.setAttribute(name, value); return element; };
  $('bands').replaceChildren(...shapes.filter(band => band.kind !== 'off').map(band => {
    const shape = svg('rect', { class: band.kind, x: percent(band.from), width: `${(band.to - band.from) / (now - from) * 100}%`, height: '100%' });
    const title = svg('title', {});
    title.textContent = `${BANDS[band.kind]}, du ${dayName(band.from)} ${clock(band.from)} au ${dayName(band.to)} ${clock(band.to)}`;
    shape.append(title);
    return shape;
  }));
  $('ticks').replaceChildren(...ticks(from, now).filter(([t]) => (t - from) / (now - from) > .05 && (t - from) / (now - from) < .95).map(([t, text]) => {
    const tick = make('span', '', text);
    tick.style.left = percent(t);
    return tick;
  }));

  const rows = [];
  let day = '', list = null;
  for (const event of inside.slice(-listed).reverse()) {
    const name = isToday(event.t) ? 'Aujourd\'hui' : new Date(event.t * 1000).getFullYear() === new Date().getFullYear() ? dayName(event.t) : dayYear(event.t);
    if (name !== day) rows.push(make('h3', '', day = name), list = make('ul', '', ''));
    list.append(row(event));
    if (event.lost) {
      const missing = make('li', 'lost', ''), text = make('span', '', plural(event.lost, 'événement') + (event.lost > 1 ? ' perdus' : ' perdu'));
      text.append(make('small', '', 'Il s\'est passé ici quelque chose que le mini PC n\'a pas reçu.'));
      missing.append(make('span', 'mark', ''), text);
      list.append(missing);
    }
  }
  $('events').replaceChildren(...(rows.length ? rows : [make('p', '', 'Rien sur cette période.')]));
  $('more').hidden = inside.length <= listed;
}

function row(event) {
  const boot = event.e.startsWith('BOOT_'), item = make('li', boot ? 'boot' : LEAVES[event.e] || '', '');
  const time = make('time', '', event.approx ? `vers ${minutes(event.t)}` : clock(event.t));
  time.dateTime = new Date(event.t * 1000).toISOString();
  const text = make('span', '', boot ? `Redémarrage : ${CAUSES[event.e.slice(5)] || 'cause inconnue'}` : EVENTS[event.e] || event.e);
  if (event.approx) text.append(make('small', '', 'Heure approximative : l\'alarme n\'avait pas l\'heure.'));
  item.append(make('span', 'mark', ''), time, text);
  return item;
}

// --- La page vit ---

let timer = 0;
async function poll() {
  if (await refresh()) await loadHistory();
  if (loaded && seconds() - drawnAt > 60) showHistory();  // la période glisse
  clearTimeout(timer);
  if (!document.hidden) timer = setTimeout(poll, reached && left() === null ? 3000 : 1000);
}

$('act').addEventListener('click', act);
$('keyform').addEventListener('submit', pasteKey);
$('delayform').addEventListener('submit', adjust);
$('delayform').addEventListener('input', () => { edited = true; write('changed', ''); });
$('delays').addEventListener('toggle', () => { if ($('delays').open || adjusting) return; edited = false; write('changed', ''); showState(); });  // refermé : rien n'est gardé de la saisie
$('rekey').addEventListener('click', () => { replacing = !replacing; showState(); if (replacing) $('key').focus(); });
$('more').addEventListener('click', () => { listed += 2 * PAGE; showHistory(); });
$('periods').addEventListener('click', event => {
  const chosen = event.target.closest('button');
  if (!chosen) return;
  for (const button of $('periods').children) button.setAttribute('aria-pressed', button === chosen);
  [days, listed] = [Number(chosen.dataset.days), PAGE];
  if (state) loadHistory();
});
document.addEventListener('visibilitychange', () => document.hidden ? clearTimeout(timer) : poll());
addEventListener('pageshow', event => { if (event.persisted) location.reload(); });  // revenue du passé, elle ne vit plus
setInterval(tick, 250);

(async () => {
  try {
    if (!crypto.subtle) throw new Error('HTTPS');
    key = await readKey();
    keyRead = true;
  } catch (error) {
    keyRead = Boolean(crypto.subtle);  // navigation privée : la clé se colle, le temps de cette page
    if (!keyRead) tell('Cette page ne peut pas donner d\'ordre : elle doit s\'ouvrir en HTTPS.', true);
  }
  poll();
})();
