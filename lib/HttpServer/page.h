#pragma once

const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta charset='utf-8'>
<meta name='viewport' content='width=device-width,initial-scale=1'>
<title>Alarme ESP32</title>
<style>
*{box-sizing:border-box;margin:0;padding:0}
:root{--acc:#484f58;--acc2:#333;--glow:none}
body{font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',sans-serif;background:#0d1117;color:#cdd9e5;padding:16px;max-width:580px;margin:0 auto;transition:background .4s}

/* Themes */
body.calm  {--acc:#3fb950;--acc2:#1a4731}
body.motion{--acc:#3b82f6;--acc2:#1e3a5f}
body.arming{--acc:#d29922;--acc2:#4d3800}
body.alert {--acc:#e74c3c;--acc2:#7f1d1d;background:#110808}

.card{background:#161b22;border:1px solid #21262d;border-radius:12px;padding:16px;margin-bottom:10px;transition:border-color .4s}
body.alert .card-status{border-color:#7f1d1d;background:#1a0a0a}

/* Header */
.header{display:flex;justify-content:space-between;align-items:center;margin-bottom:14px}
.header h2{font-size:.75em;font-weight:500;letter-spacing:.12em;text-transform:uppercase;color:#484f58}
.s-clock{font-size:1.5em;font-weight:200;color:#8b949e;letter-spacing:.03em;font-variant-numeric:tabular-nums}

/* Status */
.s-row{display:flex;align-items:center;justify-content:space-between;gap:12px}
.s-left{display:flex;align-items:center;gap:12px;flex:1}
.dot{width:13px;height:13px;border-radius:50%;flex-shrink:0;background:var(--acc);transition:background .4s}
body.alert .dot{animation:dpulse 1s ease-in-out infinite}
@keyframes dpulse{0%,100%{box-shadow:0 0 0 0 rgba(231,76,60,.6)}50%{box-shadow:0 0 0 10px rgba(231,76,60,0)}}
.s-text{font-size:1em;font-weight:600;color:var(--acc);transition:color .4s}
.s-sub{color:#484f58;font-size:.78em;margin-top:2px}
.countdown-bar{height:3px;background:#21262d;border-radius:2px;margin-top:10px;overflow:hidden;display:none}
.countdown-fill{height:100%;background:var(--acc);border-radius:2px;transition:width .9s linear}

/* Arm button */
.armbtn{padding:8px 20px;border-radius:8px;border:none;cursor:pointer;font-size:.85em;font-weight:600;letter-spacing:.04em;transition:all .25s;flex-shrink:0}
.armbtn.arm   {background:#238636;color:#fff}
.armbtn.arm:hover{background:#2ea043}
.armbtn.disarm{background:#30363d;color:#cdd9e5;border:1px solid #484f58}
.armbtn.disarm:hover{background:#3a4149;border-color:#8b949e}
.armbtn.alert {background:#e74c3c;color:#fff;animation:blink .8s step-start infinite}
@keyframes blink{50%{opacity:.6}}

/* Timeline */
.tcard-top{display:flex;align-items:center;justify-content:space-between;margin-bottom:12px;flex-wrap:wrap;gap:8px}
.controls{display:flex;align-items:center;gap:5px;flex-wrap:wrap}
.tab{padding:4px 11px;border-radius:20px;border:1px solid #30363d;background:none;color:#6e7681;cursor:pointer;font-size:.78em;transition:all .15s}
.tab:hover{color:#cdd9e5;border-color:#484f58}
.tab.on{background:#21262d;border-color:#484f58;color:#cdd9e5}
.sep{width:1px;height:16px;background:#21262d;flex-shrink:0}
.drange{display:flex;align-items:center;gap:4px;flex-wrap:wrap}
.drlbl{font-size:.75em;color:#484f58}
input[type=date]{background:transparent;border:1px solid #30363d;border-radius:6px;color:#6e7681;padding:3px 8px;font-size:.76em;outline:none}
input[type=date]::-webkit-calendar-picker-indicator{filter:invert(.3);cursor:pointer}
input[type=date].on{border-color:#e94560;color:#e94560}
svg.tl{width:100%;display:block;height:44px}
.tlabels{font-size:.7em;color:#30363d;display:flex;justify-content:space-between;margin-top:3px}
.legend{display:flex;gap:12px;margin-top:10px;flex-wrap:wrap}
.leg{display:flex;align-items:center;gap:5px;font-size:.72em;color:#484f58}
.lsq{width:9px;height:9px;border-radius:2px;flex-shrink:0}

/* Stats */
.pinfo{display:flex;justify-content:space-between;align-items:center;min-height:16px;margin-bottom:6px}
.ptitle{font-size:.76em;color:#484f58}
.stats{display:flex;gap:10px}
.stat{font-size:.75em;color:#6e7681;display:flex;align-items:center;gap:4px}
.sdot{width:6px;height:6px;border-radius:50%}

/* Events */
.ev{display:flex;justify-content:space-between;align-items:center;padding:7px 0;border-bottom:1px solid #1c2128}
.ev:last-child{border-bottom:none}
.ev-ts{color:#6e7681;font-size:.78em;font-variant-numeric:tabular-nums}
.nodate{color:#d29922}
.badge{font-size:.74em;font-weight:600;padding:2px 9px;border-radius:10px}
.empty{text-align:center;color:#30363d;padding:20px 0;font-size:.82em}
</style>
</head>
<body>

<div class='header'>
  <h2>Alarme ESP32</h2>
  <div class='s-clock' id='sclock'>--:--:--</div>
</div>

<div class='card card-status'>
  <div class='s-row'>
    <div class='s-left'>
      <div class='dot'></div>
      <div>
        <div class='s-text' id='stxt'>Chargement...</div>
        <div class='s-sub'  id='sdate'></div>
      </div>
    </div>
    <button class='armbtn arm' id='armbtn' onclick='toggleArm()'>ARMER</button>
  </div>
  <div class='countdown-bar' id='cdbar'>
    <div class='countdown-fill' id='cdfill' style='width:100%'></div>
  </div>
</div>

<div class='card'>
  <div class='tcard-top'>
    <div class='controls'>
      <button class='tab on' onclick='setTab(this,1)' >Auj.</button>
      <button class='tab'    onclick='setTab(this,7)' >7 j.</button>
      <button class='tab'    onclick='setTab(this,30)'>Mois</button>
      <button class='tab'    onclick='setTab(this,-1)'>Tout</button>
    </div>
    <div class='drange'>
      <span class='drlbl'>Du</span>
      <input type='date' id='pfrom' onchange='setDateRange()'>
      <span class='drlbl'>Au</span>
      <input type='date' id='pto' onchange='setDateRange()'>
    </div>
  </div>
  <div class='pinfo'>
    <span class='ptitle' id='ptitle'></span>
    <div class='stats' id='stats'></div>
  </div>
  <svg class='tl' id='tl' viewBox='0 0 460 44' preserveAspectRatio='none'></svg>
  <div class='tlabels'><span id='tleft'></span><span id='tright'></span></div>
  <div class='legend'>
    <div class='leg'><div class='lsq' style='background:#1a6b3c'></div>Calme</div>
    <div class='leg'><div class='lsq' style='background:#1d4ed8'></div>Mouvement</div>
    <div class='leg'><div class='lsq' style='background:#dc2626'></div>Alerte</div>
    <div class='leg'><div class='lsq' style='background:#1c2128;border:1px solid #30363d'></div>Eteint</div>
  </div>
</div>

<div class='card' id='evcard'><div class='empty'>Chargement...</div></div>

<script>
var TAB=1, PF='', PT='', HIST=[], STATE='DISARMED', CD=0;
// Événements arrivés avant que l'ESP32 ait l'heure : sans date (t nul), seulement un âge en secondes. Toujours dans la
// liste, quelle que soit la période, jamais sur la frise
var UNDATED=[];

// --- Arm/disarm ---
function toggleArm(){
  var url = (STATE==='DISARMED') ? '/arm' : '/disarm';
  // POST + en-tête X-Alarme exigés par le serveur (protection contre les requêtes d'autres sites)
  fetch(url,{method:'POST',headers:{'X-Alarme':'1'}}).catch(function(){});
  setTimeout(pollState, 300);
}

// --- Tab / date range ---
function setTab(el,d){
  document.querySelectorAll('.tab').forEach(function(t){t.classList.remove('on');});
  el.classList.add('on');
  PF=''; PT='';
  document.getElementById('pfrom').value='';
  document.getElementById('pto').value='';
  document.getElementById('pfrom').classList.remove('on');
  document.getElementById('pto').classList.remove('on');
  TAB=d; HIST=[]; render();
  pollHistory();
}
function setDateRange(){
  PF=document.getElementById('pfrom').value;
  PT=document.getElementById('pto').value;
  document.getElementById('pfrom').classList.toggle('on', PF!=='');
  document.getElementById('pto').classList.toggle('on', PT!=='');
  if(PF||PT) document.querySelectorAll('.tab').forEach(function(t){t.classList.remove('on');});
  HIST=[]; render();
  pollHistory();
}

// --- Filtering ---
function localDate(t){
  var d=new Date(t*1000);
  return d.getFullYear()+'-'+('0'+(d.getMonth()+1)).slice(-2)+'-'+('0'+d.getDate()).slice(-2);
}
function dayStart(s){
  var p=s.split('-');
  return new Date(+p[0],+p[1]-1,+p[2]).getTime()/1000;
}
function filtered(){
  if(PF||PT){
    return HIST.filter(function(e){
      var d=localDate(e.t);
      return (!PF||d>=PF) && (!PT||d<=PT);
    });
  }
  if(TAB<0) return HIST;
  return HIST.filter(function(e){return e.t>=Date.now()/1000-TAB*86400;});
}

// --- Segments for timeline ---
function buildSegments(ev,now){
  var segs=[],cur=null;
  for(var i=0;i<ev.length;i++){
    var e=ev[i];
    if(e.e==='ALARM_ON'){
      if(cur){cur.end=e.t;segs.push(cur);}
      cur={s:e.t,end:null,periods:[],ps:null,pt:null};
    } else if(e.e==='ALARM_OFF'){
      if(cur){
        if(cur.ps!==null) cur.periods.push({s:cur.ps,e:e.t,t:cur.pt});
        cur.end=e.t; segs.push(cur); cur=null;
      }
    } else if(e.e==='MOTION_START'&&cur&&cur.ps===null){
      cur.ps=e.t; cur.pt='motion';
    } else if(e.e==='MOTION_STOP'&&cur&&cur.pt==='motion'){
      cur.periods.push({s:cur.ps,e:e.t,t:'motion'}); cur.ps=null; cur.pt=null;
    } else if(e.e==='ALERT_START'&&cur){
      if(cur.ps!==null) cur.periods.push({s:cur.ps,e:e.t,t:'motion'});
      cur.ps=e.t; cur.pt='alert';
    }
  }
  if(cur){
    cur.end=now;
    if(cur.ps!==null){
      var live=(cur.pt==='motion'&&STATE==='MOTION')||(cur.pt==='alert'&&STATE==='ALERT');
      if(live) cur.periods.push({s:cur.ps,e:now,t:cur.pt});
    }
    segs.push(cur);
  }
  return segs;
}

// --- Stats ---
function calcStats(ev,now){
  var nm=0,na=0,dm=0,da=0,ms=null,as2=null;
  for(var i=0;i<ev.length;i++){
    if(ev[i].e==='MOTION_START'){nm++;ms=ev[i].t;}
    else if(ev[i].e==='MOTION_STOP'&&ms){dm+=ev[i].t-ms;ms=null;}
    else if(ev[i].e==='ALERT_START'){na++;as2=ev[i].t;}
    else if(ev[i].e==='ALARM_OFF'&&as2){da+=ev[i].t-as2;as2=null;}
  }
  if(ms&&STATE==='MOTION')dm+=now-ms;
  if(as2&&STATE==='ALERT')da+=now-as2;
  return{nm:nm,na:na,dm:Math.round(dm/60),da:Math.round(da/60)};
}

// --- Render ---
function render(){
  var ev=filtered(), now=Date.now()/1000;
  renderSVG(ev,now);
  var st=calcStats(ev,now);
  UNDATED.forEach(function(e){
    if(e.e==='MOTION_START') st.nm++;
    if(e.e==='ALERT_START')  st.na++;
  });
  var sh=document.getElementById('stats'), html='';
  if(st.nm) html+='<div class="stat"><span class="sdot" style="background:#3b82f6"></span>'+st.nm+' mvt</div>';
  if(st.na) html+='<div class="stat"><span class="sdot" style="background:#dc2626"></span>'+st.na+' alert.</div>';
  document.getElementById('stats').innerHTML=html;
  var titles={'1':"Aujourd'hui",'7':"7 derniers jours",'30':"Ce mois",'-1':"Tout l'historique"};
  document.getElementById('ptitle').textContent=(PF||PT)
    ? ((PF?'Du '+PF:'') + (PT?' au '+PT:''))
    : (titles[String(TAB)]||'');
  renderTable(ev.concat(UNDATED));   // les plus récents : ils se datent dès que l'heure arrive
}

function renderSVG(ev,now){
  // L'état de l'alarme, qu'un redémarrage ne change pas : il ne doit pas non plus décider où la frise commence
  ev=ev.filter(function(e){return e.e.indexOf('BOOT_')!==0;});
  var W=460,BY=8,BH=28,t0,win;
  if(PF||PT){
    var from=PF?dayStart(PF):(ev.length?ev[0].t:now-86400);
    var to=PT?dayStart(PT)+86400:now;
    t0=from; win=Math.max(to-from,1);
  } else if(TAB<0){
    var first=null;
    for(var i=0;i<ev.length;i++){if(ev[i].e==='ALARM_ON'){first=ev[i].t;break;}}
    t0=first?first-60:now-3600; win=now-t0;
  } else {win=TAB*86400; t0=now-win;}

  var out='<rect width="460" height="44" fill="#0d1117"/>'
         +'<rect x="0" y="'+BY+'" width="460" height="'+BH+'" fill="#1c2128" rx="5"/>';

  var hstep=((!PF&&!PT)&&TAB===1)?6:((!PF&&!PT)&&TAB===7?24:0);
  if(hstep>0){
    for(var ts2=t0+hstep*3600;ts2<t0+win;ts2+=hstep*3600){
      var xm=Math.round((ts2-t0)/win*W);
      out+='<line x1="'+xm+'" y1="'+BY+'" x2="'+xm+'" y2="'+(BY+BH)+'" stroke="#21262d" stroke-width="1"/>';
    }
  }

  var segs=buildSegments(ev,now);
  var colP={motion:'#1d4ed8',alert:'#dc2626'};
  for(var i=0;i<segs.length;i++){
    var seg=segs[i];
    var ss=Math.max(seg.s,t0), se=Math.min(seg.end,t0+win);
    if(se<=ss)continue;
    var gx1=Math.round((ss-t0)/win*W), gx2=Math.round((se-t0)/win*W);
    out+='<rect x="'+gx1+'" y="'+BY+'" width="'+(gx2-gx1)+'" height="'+BH+'" fill="#1a6b3c" rx="3"/>';
    for(var j=0;j<seg.periods.length;j++){
      var p=seg.periods[j];
      var ps=Math.max(p.s,t0), pe=Math.min(p.e,t0+win);
      if(pe<=ps)continue;
      var px1=Math.round((ps-t0)/win*W), pw=Math.max(Math.round((pe-t0)/win*W)-px1,3);
      out+='<rect x="'+px1+'" y="'+BY+'" width="'+pw+'" height="'+BH+'" fill="'+(colP[p.t]||'#888')+'" rx="2"/>';
    }
  }
  document.getElementById('tl').innerHTML=out;

  if(PF||PT){
    document.getElementById('tleft').textContent=PF||'';
    document.getElementById('tright').textContent=PT||'maintenant';
  } else {
    var labs={'1':'- 24h','7':'- 7 j.','30':'- 30 j.'};
    document.getElementById('tleft').textContent=TAB<0?(ev.length?ev[0].ts.substring(0,10):''):(labs[String(TAB)]||'');
    document.getElementById('tright').textContent='maintenant';
  }
}

function ago(s){
  if(s<60)    return s+' s';
  if(s<3600)  return Math.floor(s/60)+' min';
  if(s<86400) return Math.floor(s/3600)+' h '+('0'+Math.floor(s%3600/60)).slice(-2);
  return Math.floor(s/86400)+' j';
}

function renderTable(ev){
  var map={
    'ALARM_ON': ['Arme','#484f58','rgba(72,79,88,.15)'],
    'ALARM_OFF':['Desarme','#6e7681','rgba(110,118,129,.15)'],
    'MOTION_START':['Mouvement','#3b82f6','rgba(59,130,246,.12)'],
    'MOTION_STOP': ['Calme','#3fb950','rgba(63,185,80,.1)'],
    'ALERT_START': ['Alerte','#e74c3c','rgba(231,76,60,.15)']
  };
  // Un redémarrage de l'ESP32 : BOOT_ et sa cause
  var why={POWER:'mise sous tension',BROWNOUT:'baisse de tension',WATCHDOG:'blocage',CRASH:'plantage',SOFTWARE:'logiciel'};
  var rows='', list=ev.slice().reverse().slice(0,50);
  for(var i=0;i<list.length;i++){
    var m=map[list[i].e];
    if(list[i].e.indexOf('BOOT_')===0) m=['Redémarrage : '+(why[list[i].e.slice(5)]||'cause inconnue'),'#d29922','rgba(210,153,34,.15)'];
    if(!m) continue;
    var when=list[i].t===null
      ? '<span class="ev-ts nodate">Heure non synchronisée, il y a '+ago(list[i].age)+'</span>'
      : '<span class="ev-ts">'+list[i].ts+'</span>';
    rows+='<div class="ev">'+when
         +'<span class="badge" style="background:'+m[2]+';color:'+m[1]+'">'+m[0]+'</span></div>';
  }
  document.getElementById('evcard').innerHTML=rows||'<div class="empty">Aucun evenement</div>';
}

// --- Polling ---
// Le délai en cours, d'entrée ou de sortie : sa durée vient de l'ESP32
function showCountdown(total){
  document.getElementById('cdbar').style.display='block';
  document.getElementById('cdfill').style.width=Math.min(100,Math.round(CD/total*100))+'%';
}
function applyState(d){
  STATE=d.state; CD=d.countdown||0;
  var body=document.body;

  if(STATE==='DISARMED'){
    body.className='';
    document.getElementById('stxt').textContent='Desarme';
    document.getElementById('armbtn').textContent='ARMER';
    document.getElementById('armbtn').className='armbtn arm';
    document.getElementById('cdbar').style.display='none';
  } else if(STATE==='ARMING'){
    body.className='arming';
    document.getElementById('stxt').textContent='Armement \u2014 Sortez ! ('+CD+'s)';
    document.getElementById('armbtn').textContent='DESARMER';
    document.getElementById('armbtn').className='armbtn disarm';
    showCountdown(d.exitDelay);
  } else if(STATE==='CALM'){
    body.className='calm';
    document.getElementById('stxt').textContent='Arme \u2014 Calme';
    document.getElementById('armbtn').textContent='DESARMER';
    document.getElementById('armbtn').className='armbtn disarm';
    document.getElementById('cdbar').style.display='none';
  } else if(STATE==='MOTION'){
    body.className='motion';
    document.getElementById('stxt').textContent='Mouvement \u2014 Desarmez ! ('+CD+'s)';
    document.getElementById('armbtn').textContent='DESARMER';
    document.getElementById('armbtn').className='armbtn disarm';
    showCountdown(d.entryDelay);
  } else if(STATE==='ALERT'){
    body.className='alert';
    document.getElementById('stxt').textContent='\u26a0 ALERTE';
    document.getElementById('armbtn').textContent='DESARMER';
    document.getElementById('armbtn').className='armbtn alert';
    document.getElementById('cdbar').style.display='none';
  }

  var p=d.time.split(' ');
  document.getElementById('sdate').textContent=p[0]||'';
  document.getElementById('sclock').textContent=p[1]||'';
  renderSVG(filtered(),Date.now()/1000);
}

function histUrl(){
  var now=new Date();
  var today=now.getFullYear()+'-'+('0'+(now.getMonth()+1)).slice(-2)+'-'+('0'+now.getDate()).slice(-2);
  if(PF||PT) return '/history?from='+(PF||'')+'&to='+(PT||today);
  if(TAB<0)  return '/history?to='+today;   // Tout -> toute la SD
  // Un jour de plus que la fenêtre : l'affichage est glissant (24 h, 7 j, 30 j), pas calé sur minuit
  var d=new Date(); d.setDate(d.getDate()-TAB);
  var from=d.getFullYear()+'-'+('0'+(d.getMonth()+1)).slice(-2)+'-'+('0'+d.getDate()).slice(-2);
  return '/history?from='+from+'&to='+today;
}

// Session périmée (mot de passe changé, cookie effacé) : la même adresse montre alors la connexion
function getJson(url){
  return fetch(url).then(function(r){
    if(r.status===401){location.reload(); throw r;}
    return r.json();
  });
}
function pollState(){
  getJson('/state').then(applyState).catch(function(){});
}
function pollHistory(){
  getJson(histUrl()).then(function(d){
    UNDATED=d.filter(function(e){return e.t===null;});
    // Tri chronologique : l'ordre de lecture des fichiers SD n'est pas garanti (tri stable : l'ordre d'un même fichier est conservé)
    HIST=d.filter(function(e){return e.t!==null;}).sort(function(a,b){return a.t-b.t;}); render();
  }).catch(function(){});
}

pollState(); pollHistory();
setInterval(pollState,   3000);
setInterval(pollHistory, 10000);
</script>
</body>
</html>
)rawliteral";

// Sans session, la même adresse rend ceci (ADR-0014)
const char LOGIN_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang='fr'>
<head>
<meta charset='utf-8'>
<meta name='viewport' content='width=device-width,initial-scale=1'>
<title>Alarme ESP32</title>
<style>
*{box-sizing:border-box;margin:0}
body{font-family:system-ui,sans-serif;background:#0d1117;color:#cdd9e5;display:flex;justify-content:center;padding:10vh 16px 16px}
form{width:100%;max-width:360px;background:#161b22;border:1px solid #30363d;border-radius:12px;padding:20px}
h1{font-size:1.2rem;margin-bottom:16px}
label{display:block;font-size:.9rem;color:#9aa5b1;margin-bottom:6px}
/* 16px au moins : en dessous, certains téléphones agrandissent la page en entrant dans le champ */
input,button{width:100%;font:inherit;font-size:1rem;border-radius:8px;padding:12px}
input{border:1px solid #484f58;background:#0d1117;color:inherit;margin-bottom:16px}
button{border:0;background:#238636;color:#fff;font-weight:600;padding:14px;cursor:pointer}
button:disabled{opacity:.6}
input:focus-visible,button:focus-visible{outline:2px solid #58a6ff;outline-offset:1px}
[role=alert]:not(:empty){background:#4c1519;border:1px solid #a3333d;border-radius:8px;padding:10px 12px;margin-bottom:16px}
</style>
</head>
<body>
<form>
<h1>Alarme ESP32</h1>
<p role='alert' id='said'></p>
<input name='username' autocomplete='username' value='alarme' hidden>
<label for='password'>Mot de passe</label>
<input id='password' name='password' type='password' autocomplete='current-password' required autofocus>
<button>Se connecter</button>
</form>
<script>
var form=document.forms[0], pass=document.getElementById('password'), button=document.querySelector('button');
function say(text){ document.getElementById('said').textContent=text; button.disabled=false; pass.select(); }
form.onsubmit=function(ev){
  ev.preventDefault();
  button.disabled=true;
  // En hexadécimal dans un en-tête : tout caractère y passe, et l'ESP32 n'a pas de corps à attendre
  var hex='';
  new TextEncoder().encode(pass.value.normalize('NFC')).forEach(function(b){hex+=('0'+b.toString(16)).slice(-2);});
  fetch('/login',{method:'POST',headers:{'X-Alarme':'1','X-Alarme-Password':hex}}).then(function(r){
    if(r.ok) location.reload();
    else if(r.status===429) say("Trop d'essais. Réessaie dans "+r.headers.get('Retry-After')+' s.');
    else say('Mot de passe faux.');
  }).catch(function(){ say("L'alarme ne répond pas. Réessaie."); });
};
</script>
</body>
</html>
)rawliteral";
