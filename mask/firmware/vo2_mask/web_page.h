// web_page.h — standalone page served by the mask (iPad / iPhone, no Pi needed)
#pragma once
#include <Arduino.h>

static const char WEB_PAGE[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="fr"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="apple-mobile-web-app-capable" content="yes">
<title>Masque VO2</title>
<style>
:root{--bg:#0d1117;--card:#161b22;--fg:#e6edf3;--mut:#8b949e;--acc:#3fb950;--warn:#d29922;--bad:#f85149}
*{box-sizing:border-box}body{margin:0;font:16px -apple-system,system-ui,sans-serif;background:var(--bg);color:var(--fg);padding:12px}
h1{font-size:18px;margin:0 0 8px;display:flex;justify-content:space-between;align-items:center}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:8px}
.c{background:var(--card);border-radius:10px;padding:10px}
.l{color:var(--mut);font-size:13px}.v{font-size:30px;font-weight:600;font-variant-numeric:tabular-nums}
.big .v{font-size:56px;color:var(--acc)}.u{font-size:14px;color:var(--mut);margin-left:4px}
#flags{color:var(--warn);font-size:14px;min-height:18px;margin:6px 0}
button{background:#21262d;color:var(--fg);border:1px solid #30363d;border-radius:8px;padding:10px 14px;font-size:15px;margin:3px}
button.p{background:#238636;border-color:#2ea043}button.s{background:#da3633;border-color:#f85149}
canvas{width:100%;height:220px;background:var(--card);border-radius:10px;margin-top:8px}
#log{font:12px ui-monospace,monospace;color:var(--mut);white-space:pre-wrap;max-height:120px;overflow:auto}
a{color:#58a6ff}table{width:100%;font-size:14px}td{padding:4px 0}
</style></head><body>
<h1><span>Masque VO₂</span><span id="sess" class="l">—</span></h1>
<div class="grid">
 <div class="c big"><div class="l">VO₂ (30 s)</div><div><span class="v" id="vo2kg">—</span><span class="u">mL/kg/min</span></div></div>
 <div class="c"><div class="l">VO₂</div><span class="v" id="vo2">—</span><span class="u">mL/min</span></div>
 <div class="c"><div class="l">VE</div><span class="v" id="ve">—</span><span class="u">L/min</span></div>
 <div class="c"><div class="l">RER</div><span class="v" id="rer">—</span></div>
 <div class="c"><div class="l">Fréquence resp.</div><span class="v" id="rf">—</span><span class="u">/min</span></div>
 <div class="c"><div class="l">Volume courant</div><span class="v" id="vt">—</span><span class="u">L</span></div>
 <div class="c"><div class="l">FeO₂ / FeCO₂</div><span class="v" id="fe" style="font-size:22px">—</span></div>
 <div class="c"><div class="l">Pic VO₂ (séance)</div><span class="v" id="peak">—</span><span class="u">mL/kg/min</span></div>
</div>
<div id="flags"></div>
<canvas id="ch" width="900" height="300"></canvas>
<div class="c" style="margin-top:8px">
 <button class="p" onclick="cmd('start')">Démarrer</button><button class="s" onclick="cmd('stop')">Arrêter</button>
 <button onclick="cmd('mark palier')">Marqueur</button>
 <button onclick="if(confirm('Masque retiré, chambre rincée à l\'air ambiant ?'))cmd('cal o2')">Calib. O₂</button>
 <button onclick="cmd('zero')">Zéro débit</button>
 <button onclick="m=prompt('Poids (kg)');if(m)cmd('mass '+m)">Poids</button>
 <div id="log"></div>
</div>
<div class="c" style="margin-top:8px"><div class="l">Enregistrements dans le masque</div><table id="files"></table></div>
<script>
const $=id=>document.getElementById(id),H=[],MAXH=900;
const FL={o2_uncal:'O₂ non calibré',no_co2:'pas de CO₂ (RER supposé)',dp_sat:'débit saturé',sdp_err:'capteur de débit absent',no_bme:'pression absente',o2_range:'O₂ hors plage (fuite ?)',no_o2:'cellule O₂ absente',cal:'calibration en cours'};
function f(x,d){return (x===undefined||x===null||isNaN(x))?'—':Number(x).toFixed(d)}
async function cmd(c){try{const r=await fetch('/api/cmd?c='+encodeURIComponent(c));$('log').textContent=(await r.text())+$('log').textContent;files()}catch(e){$('log').textContent='erreur réseau\n'+$('log').textContent}}
async function files(){try{const r=await fetch('/api/sessions'),j=await r.json();$('files').innerHTML=j.reverse().map(x=>`<tr><td><a href="/dl?f=${x.name}">${x.name}</a></td><td>${(x.size/1024).toFixed(0)} ko</td></tr>`).join('')||'<tr><td class=l>aucun</td></tr>'}catch(e){}}
function draw(){const c=$('ch'),g=c.getContext('2d'),W=c.width,Hh=c.height;g.clearRect(0,0,W,Hh);
 if(H.length<2)return;const vmax=Math.max(20,...H.map(p=>p.k||0))*1.1,emax=Math.max(20,...H.map(p=>p.e||0))*1.1;
 g.strokeStyle='#30363d';g.fillStyle='#8b949e';g.font='20px sans-serif';
 for(let i=0;i<=4;i++){const y=Hh-i*Hh/4;g.beginPath();g.moveTo(0,y);g.lineTo(W,y);g.stroke();g.fillText((vmax*i/4).toFixed(0),4,y-4)}
 const line=(key,max,col)=>{g.strokeStyle=col;g.lineWidth=3;g.beginPath();H.forEach((p,i)=>{const x=i*W/(MAXH-1),y=Hh-(p[key]||0)/max*Hh;i?g.lineTo(x,y):g.moveTo(x,y)});g.stroke()};
 line('e',emax,'#58a6ff');line('k',vmax,'#3fb950');
 g.fillStyle='#3fb950';g.fillText('VO₂ mL/kg/min',W-330,24);g.fillStyle='#58a6ff';g.fillText('VE L/min (max '+emax.toFixed(0)+')',W-330,48)}
async function tick(){try{const r=await fetch('/api/live',{cache:'no-store'}),d=await r.json(),ok=d.valid==1;
 $('vo2kg').textContent=ok?f(d.vo2kg,1):'—';$('vo2').textContent=ok?f(d.vo2,0):'—';$('ve').textContent=f(d.ve,1);
 $('rer').textContent=ok&&d.flags.indexOf('no_co2')<0?f(d.rer,2):'—';$('rf').textContent=f(d.rf,0);$('vt').textContent=f(d.vt,2);
 $('fe').textContent=f(d.feo2*100,2)+' / '+f(d.feco2*100,2)+' %';$('peak').textContent=d.peak_vo2kg>0?f(d.peak_vo2kg,1):'—';
 $('sess').textContent=d.sess?('● '+Math.floor(d.sess_s/60)+':'+String(d.sess_s%60).padStart(2,'0')):'pas d\'enregistrement';
 $('flags').textContent=(d.flags||'').split('|').filter(x=>x).map(x=>FL[x]||x).join(' · ');
 if(!H.length||H[H.length-1].s!==d.seq){H.push({s:d.seq,k:ok?d.vo2kg:null,e:d.ve});if(H.length>MAXH)H.shift();draw()}
}catch(e){$('flags').textContent='masque injoignable'}}
setInterval(tick,1000);tick();files();
</script></body></html>)HTML";
