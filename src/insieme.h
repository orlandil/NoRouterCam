// NoRouterCam — pagina d'insieme (servita dal capo su http://192.168.4.1/): l'anteprima di tutte le telecamere della
// rete, che compaiono da sole quando si accendono. Un tocco apre la pagina vera di quella telecamera (/cam).
// Le anteprime le chiede il browser direttamente a ogni telecamera, una alla volta (il capo non inoltra immagini):
// ognuna si aggiorna ogni 3-60 secondi: si regola da sola su quanto è veloce il collegamento e su quante sono. Senza internet l'ora la dà questa pagina (/api/ora).
// Aggiornamento di data e ora: finché una telecamera non conferma (ora vera, foto già spostate) la sua anteprima non
// si apre e mostra l'avanzamento; in alto quante sono pronte. PAGINA_ATTESA: /cam di una telecamera in quel momento.
// ⚙ = rete WiFi di casa (facoltativa): la scelta si manda a ogni telecamera dell'elenco (/api/esterna), per ultima a
// quella che dà la pagina (se è il capo, appena cambia rete la pagina smette di rispondere).
#pragma once

static const char PAGINA_INSIEME[] = R"HTML(<!DOCTYPE html>
<html lang="it"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>NoRouterCam</title>
<style>
:root{--bg:#121418;--card:#1c1f25;--text:#eceef2;--muted:#9097a3;--accent:#f0b04f}
*{box-sizing:border-box}[hidden]{display:none!important}body{margin:0;background:var(--bg);color:var(--text);font:16px/1.4 system-ui,sans-serif}
main{max-width:1200px;margin:0 auto;padding:14px}h1{font-size:22px;margin:4px 2px 14px}h1 small{color:var(--muted);font-weight:400;font-size:15px}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(260px,1fr));gap:12px}
a.t{display:block;background:var(--card);border-radius:14px;overflow:hidden;color:inherit;text-decoration:none}
a.t .img{position:relative;aspect-ratio:4/3;background:#000}a.t img{width:100%;height:100%;object-fit:cover;display:block}
a.t .no{position:absolute;inset:0;display:flex;align-items:center;justify-content:center;color:var(--muted);font-size:14px;text-align:center;padding:10px}
a.t .n{padding:10px 12px;font-weight:600;display:flex;justify-content:space-between;gap:8px}a.t .n span{color:var(--muted);font-weight:400;font-size:13px}
.vuoto{color:var(--muted);text-align:center;padding:40px 10px}.piede{color:var(--muted);font-size:13px;margin:18px 2px;display:flex;gap:16px;flex-wrap:wrap}
.piede a{color:var(--accent)}
.agg{background:var(--card);border-radius:14px;padding:12px 14px;margin:0 0 12px}.agg b{display:block;margin-bottom:6px}
.bar{height:8px;border-radius:4px;background:var(--bg);overflow:hidden}.bar i{display:block;height:100%;width:0;background:var(--accent);transition:width .4s}
a.t.chiusa{pointer-events:none}a.t .att{position:absolute;left:0;right:0;bottom:0;padding:8px 10px;background:rgba(0,0,0,.65);font-size:13px}
a.t .att .bar{margin-top:5px;height:5px}
h1{display:flex;align-items:center;justify-content:space-between;gap:10px}
.ic{background:var(--card);border:0;color:var(--text);font-size:20px;width:44px;height:44px;border-radius:12px;cursor:pointer;flex:none}
.pan{background:var(--card);border-radius:14px;padding:14px 16px;margin:0 0 14px;max-width:560px}.pan>b{font-size:17px}
.pan p{color:var(--muted);margin:6px 0 10px;font-size:14px}.pan label{display:block;font-size:14px;margin:12px 0 5px}
.riga{display:flex;gap:8px}.riga>select,.riga>input{flex:1;min-width:0}
.pan select,.pan input{background:var(--bg);color:var(--text);border:1px solid #343b46;border-radius:10px;padding:11px 10px;font:inherit}
.pan button{font:inherit;border-radius:10px;cursor:pointer}.pan .pri{background:var(--accent);color:#16181c;border:0;padding:12px 18px;font-weight:600;margin-top:14px}
.pan .sec{background:none;color:var(--accent);border:1px solid #343b46;padding:10px 12px}.pan .st{color:var(--text)}.pan .msg{color:var(--accent);margin-bottom:0}
.pan .msg a{color:var(--accent);font-weight:600}.pan .err{color:#ff7a6b}#pTorna{margin-top:14px}
</style></head><body><main>
<h1><span id="h">NoRouterCam <small id="quante"></small></span><button class="ic" id="setB">⚙</button></h1>
<div class="pan" id="pan" hidden>
<b id="pT"></b><p id="pD"></p><p class="st" id="pStato"></p>
<label for="pRete" id="lRete"></label><div class="riga"><select id="pRete"></select><button class="sec" id="pCerca"></button></div>
<div id="pAltraR" hidden><label for="pAltra" id="lAltra"></label><input id="pAltra" maxlength="32" autocomplete="off" style="width:100%"></div>
<label for="pPass" id="lPass"></label><div class="riga"><input id="pPass" type="password" maxlength="64" autocomplete="off"><button class="sec" id="pVedi">👁</button></div>
<button class="pri" id="pUsa"></button><br><button class="sec" id="pTorna" hidden></button>
<p class="msg" id="pMsg"></p>
<hr style="border:0;border-top:1px solid #343b46;margin:18px 0"><b id="wT" style="font-size:17px"></b><p id="wD"></p>
<label for="wA" id="lwA"></label><input id="wA" type="password" maxlength="64" autocomplete="new-password" style="width:100%">
<label for="wP" id="lwP"></label><input id="wP" type="password" maxlength="40" autocomplete="off" style="width:100%">
<button class="pri" id="wUsa"></button> <button class="sec" id="wEsci"></button>
<p class="msg" id="wMsg"></p>
</div>
<div class="agg" id="estr" hidden></div>
<div class="agg" id="agg" hidden><b id="aggT"></b><div class="bar"><i id="aggB"></i></div></div>
<div class="grid" id="g"></div>
<p class="vuoto" id="vuoto" hidden></p>
<div class="piede"><span id="ora"></span><span id="rete"></span><a href="/etichetta" target="_blank" id="eti">Etichetta da stampare</a></div>
</main>
<script src="/sicurezza.js"></script><script>if(!SIC.tok())SIC.entra()</script>
<script>
const fetch=SIC.f;   // con il gettone; se non vale più si torna alla password
const EN=!/^it\b/i.test(navigator.language||"it"),T=(a,b)=>EN?b:a,$=i=>document.getElementById(i);
const es=s=>String(s).replace(/[&<>"]/g,c=>({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;"}[c]));
document.title="NoRouterCam";$("eti").textContent=T("Etichetta da stampare","Label to print");
let tel=[];const tiles=new Map();   // mac -> {a, img, no, url, errori}
// senza internet l'ora la dà chi guarda la pagina (il capo la passa alle altre telecamere)
const daiOra=()=>fetch("/api/ora?t="+Math.floor(Date.now()/1000)).catch(()=>{});
daiOra();setInterval(daiOra,600000);
function bello(n){n=String(n||"").replace(/-/g," ");return n.charAt(0).toUpperCase()+n.slice(1)}
function elenco(){
  fetch("/api/telecamere",{cache:"no-store"}).then(r=>r.json()).then(l=>{
    tel=l.sort((a,b)=>bello(a.nome).localeCompare(bello(b.nome)));
    const visti=new Set();
    for(const c of tel){
      visti.add(c.mac);let x=tiles.get(c.mac);
      if(!x){
        const a=document.createElement("a");a.className="t";
        a.innerHTML=`<div class="img"><img alt=""><div class="no">${T("Carico…","Loading…")}</div><div class="att" hidden><span></span><div class="bar"><i></i></div></div></div><div class="n"><b></b><span></span></div>`;
        x={a,img:a.querySelector("img"),no:a.querySelector(".no"),att:a.querySelector(".att"),url:"",errori:0,ult:0,ms:0};tiles.set(c.mac,x);
      }
      x.ip=c.ip;x.a.href=`http://${c.ip}/cam#k=${SIC.tok()}`;x.a.querySelector("b").textContent=bello(c.nome);
      // finché non ha confermato data e ora (e spostato le foto) non si apre
      x.a.classList.toggle("chiusa",!c.pronta);x.att.hidden=!!c.pronta;
      if(!c.pronta){x.att.querySelector("span").textContent=perc(c);x.att.querySelector("i").style.width=quanto(c)+"%"}
      $("g").appendChild(x.a);   // nell'ordine dei nomi
    }
    for(const [m,x] of tiles)if(!visti.has(m)){x.a.remove();if(x.url)URL.revokeObjectURL(x.url);tiles.delete(m)}
    const pronte=tel.filter(c=>c.pronta).length;
    $("agg").hidden=pronte===tel.length;
    $("aggT").textContent=T(`Aggiornamento di data e ora: ${pronte} di ${tel.length} telecamere pronte`,`Updating date and time: ${pronte} of ${tel.length} cameras ready`);
    $("aggB").style.width=(tel.length?Math.round(tel.reduce((n,c)=>n+(c.pronta?100:quanto(c)),0)/tel.length):0)+"%";
    clearTimeout(elencoT);elencoT=setTimeout(elenco,pronte===tel.length?5000:1500);   // durante l'aggiornamento più spesso
    $("quante").textContent=tel.length>1?"· "+tel.length:"";
    $("vuoto").hidden=tel.length>1;
    $("vuoto").textContent=T("Accendi le altre telecamere: compaiono qui da sole, in meno di un minuto.","Switch on the other cameras: they show up here by themselves, within a minute.");
  }).catch(()=>{clearTimeout(elencoT);elencoT=setTimeout(elenco,3000)});
}
let elencoT=0;
// avanzamento di una telecamera che non ha ancora confermato: in attesa dell'ora, elenco delle foto, spostamento
function quanto(c){return c.corr&&c.tot?Math.min(99,Math.round(c.fatti*100/c.tot)):0}
function perc(c){return !c.corr?T("Aspetto data e ora…","Waiting for date and time…"):!c.tot?T("Preparo le foto…","Preparing the photos…")
  :T(`Sposto le foto: ${c.fatti} di ${c.tot}`,`Moving the photos: ${c.fatti} of ${c.tot}`)}
// un fotogramma alla volta, solo per vedere com'è la situazione (la diretta si chiede dalla pagina della telecamera).
// Ogni quanto lo decide la rete: 3 volte il tempo misurato per un giro di tutte, da 3 a 60 secondi. Se va bene sono di più, se
// il collegamento è lento o le telecamere sono tante calano: resta occupata al massimo un terzo del tempo circa
const ogni=()=>Math.min(60000,Math.max(3000,3*[...tiles.values()].reduce((s,x)=>s+x.ms,0)));
const poi=x=>x.ult+(x.errori&&x.errori<3?3000:ogni());
function prossima(){
  const l=[...tiles.values()].filter(x=>Date.now()>=poi(x)).sort((a,b)=>a.ult-b.ult);
  if(!l.length||document.hidden){setTimeout(prossima,500);return}
  const x=l[0],t0=Date.now(),c=new AbortController(),to=setTimeout(()=>c.abort(),12000);
  fetch(`http://${x.ip}/foto.jpg?t=${Date.now()}`,{signal:c.signal,cache:"no-store"}).then(r=>{if(!r.ok)throw 0;return r.blob()}).then(b=>{
    const u=URL.createObjectURL(b);x.img.src=u;if(x.url)URL.revokeObjectURL(x.url);x.url=u;x.errori=0;x.ult=Date.now();x.ms=x.ult-t0;x.no.hidden=true;
    x.a.querySelector(".n span").textContent=new Date().toLocaleTimeString(EN?"en-GB":"it-IT",{hour:"2-digit",minute:"2-digit",second:"2-digit"});
  }).catch(()=>{x.ult=Date.now();if(++x.errori>=3){x.ms=0;x.no.hidden=false;x.no.textContent=T("Non risponde: è accesa?","Not answering: is it on?")}})
  .finally(()=>{clearTimeout(to);setTimeout(prossima,250)});
}
// ---- rete WiFi di casa ----
let RETE="NoRouterCam";const ERR={"rete non trovata":"network not found","non riesco a entrare: password sbagliata?":"cannot join: wrong password?","rete persa":"network lost"};
let est={},retiFatte=false;
$("setB").title=$("setB").ariaLabel=T("Rete WiFi di casa","Home WiFi network");
$("pT").textContent=T("Rete WiFi di casa (facoltativa)","Home WiFi network (optional)");
$("pD").textContent=T("Se in casa c'è il WiFi, le telecamere possono usare quello: prendono data e ora da internet e le vedi da ogni telefono o PC di casa, senza cambiare rete. Se il WiFi di casa si spegne tornano da sole alla loro rete.",
 "If there is WiFi at home, the cameras can use it: they take date and time from the internet and you see them from any phone or PC at home, without switching network. If the home WiFi goes off they go back to their own network by themselves.");
$("lRete").textContent=T("Rete","Network");$("lAltra").textContent=T("Nome della rete","Network name");$("lPass").textContent=T("Password","Password");
$("pCerca").textContent=T("Cerca","Search");$("pUsa").textContent=T("Usa questa rete","Use this network");
$("pTorna").textContent=T("Torna alla rete delle telecamere","Back to the cameras' network");
$("setB").onclick=()=>{$("pan").hidden=!$("pan").hidden;if(!$("pan").hidden){estStato();if(!retiFatte)cercaReti()}};
$("pVedi").onclick=()=>{const p=$("pPass");p.type=p.type==="password"?"text":"password"};
$("pRete").onchange=()=>{$("pAltraR").hidden=$("pRete").value!=="\u0001"};
function estStato(){fetch("/api/esterna",{cache:"no-store"}).then(r=>r.json()).then(e=>{est=e;RETE=e.rete;$("estr").hidden=!e.estranea;mostraEst()}).catch(()=>{})}
function mostraEst(){
  const e=est.errore?" ("+T(est.errore,ERR[est.errore]||est.errore)+")":"";
  $("pStato").textContent=est.attiva?T(`Adesso sono sulla rete di casa «${est.es}».`,`Right now they are on the home network “${est.es}”.`)
   :est.es?T(`Scelta la rete di casa «${est.es}», ma adesso non la trovano${e}: usano la loro rete «${RETE}» e riprovano ogni 2 minuti.`,`Home network “${est.es}” chosen, but right now they can't find it${e}: they use their own “${RETE}” network and retry every 2 minutes.`)
   :T(`Adesso usano la loro rete «${RETE}».`,`Right now they use their own “${RETE}” network.`);
  $("pTorna").hidden=!est.es;
  $("rete").textContent=est.attiva?T(`Rete di casa «${est.es}»`,`Home network “${est.es}”`):T(`Rete «${RETE}»`,`Network “${RETE}”`);
}
function cercaReti(){
  const b=$("pCerca"),sel=$("pRete");b.disabled=true;b.textContent=T("Cerco…","Searching…");
  fetch("/api/reti",{cache:"no-store"}).then(r=>r.json()).then(l=>{
    retiFatte=true;const prima=sel.value;sel.innerHTML="";
    for(const n of l){const o=new Option(n.s+(n.c?"":T(" (aperta)"," (open)")),n.s);sel.add(o)}
    sel.add(new Option(T("Altra rete (scrivo il nome)…","Other network (type the name)…"),"\u0001"));
    if([...sel.options].some(o=>o.value===prima))sel.value=prima;else if(est.es&&l.some(n=>n.s===est.es))sel.value=est.es;
    sel.onchange();
  }).catch(()=>{}).finally(()=>{b.disabled=false;b.textContent=T("Cerca","Search")});
}
async function invia(s,p){
  const K=await SIC.conferma(T("Rete di casa: conferma con la password","Home network: confirm with the password"));if(!K)throw new Error(T("annullato","cancelled"));
  const o={s,p,v:Math.floor(Date.now()/1000)};
  await SIC.manda(K,"","esterna",{s:"",p:"",v:0});   // prova la password: v = 0 non cambia niente
  await Promise.allSettled(tel.filter(c=>!c.io).map(c=>SIC.manda(K,`http://${c.ip}`,"esterna",o)));
  await SIC.manda(K,"","esterna",o);
}
function msg(h,err){$("pMsg").className=err?"msg err":"msg";$("pMsg").innerHTML=h}
$("pUsa").onclick=()=>{
  const s=$("pRete").value==="\u0001"?$("pAltra").value.trim():$("pRete").value,p=$("pPass").value;
  if(!s){msg(es(T("Scegli prima la rete.","Choose the network first.")),1);return}
  if(p&&p.length<8){msg(es(T("La password del WiFi ha almeno 8 caratteri.","The WiFi password has at least 8 characters.")),1);return}
  $("pUsa").disabled=true;msg(es(T("Mando la rete alle telecamere…","Sending the network to the cameras…")));
  invia(s,p).then(()=>msg(es(T(`Fatto. Tra pochi secondi le telecamere passano alla rete «${s}» e questa pagina smette di rispondere. Collega il telefono alla rete «${s}» e apri `,
   `Done. In a few seconds the cameras move to the network “${s}” and this page stops answering. Connect the phone to “${s}” and open `))+
   '<a href="http://noroutercam.local/">noroutercam.local</a>'+es(T(" (se la password è sbagliata, tra un minuto tornano qui sulla loro rete)."," (if the password is wrong, within a minute they come back here on their own network)."))))
  .catch(e=>msg(es(T("Non riuscito: ","Failed: ")+e.message),1)).finally(()=>{$("pUsa").disabled=false});
};
$("pTorna").onclick=()=>{
  $("pTorna").disabled=true;
  invia("","").then(()=>msg(es(T(`Fatto. Le telecamere tornano alla loro rete «${RETE}»: collega il telefono a quella (QR dell'etichetta) e apri `,`Done. The cameras go back to their “${RETE}” network: connect the phone to it (QR on the label) and open `))+
   '<a href="http://192.168.4.1/">192.168.4.1</a>'))
  .catch(e=>msg(es(T("Non riuscito: ","Failed: ")+e.message),1)).finally(()=>{$("pTorna").disabled=false});
};
$("pCerca").onclick=cercaReti;
// ---- password ----
$("estr").textContent=T("Una telecamera prova a entrare con una password d'accesso diversa: premi 5 volte il suo tasto RST e configurala di nuovo.","A camera is trying to join with a different access password: press its RST button 5 times and set it up again.");
$("wT").textContent=T("Password","Passwords");
$("wD").textContent=T("Cambiandole, tutti i telefoni devono rifare l'accesso. Le telecamere devono essere tutte accese: una spenta resta fuori e va riconfigurata.","When you change them every phone has to log in again. All the cameras must be on: one that is off is left out and has to be set up again.");
$("lwA").textContent=T("Nuova password d'accesso (almeno 10 caratteri)","New access password (at least 10 characters)");$("lwP").textContent=T("Nuova password della rete WiFi delle telecamere (vuota = non cambia)","New WiFi password of the cameras' network (empty = unchanged)");
$("wUsa").textContent=T("Cambia","Change");$("wEsci").textContent=T("Esci da questo telefono","Log out on this device");$("wEsci").onclick=SIC.entra;
const wMsg=(m,e)=>{$("wMsg").className=e?"msg err":"msg";$("wMsg").textContent=m};
$("wUsa").onclick=async()=>{
  const a=$("wA").value,p=$("wP").value;
  if(a.length<10)return wMsg(T("La password d'accesso ha almeno 10 caratteri.","The access password has at least 10 characters."),1);
  if(p&&(p.length<10||!/^[ -~]+$/.test(p)||/[\\;,:"]/.test(p)))return wMsg(T("Password WiFi: da 10 a 40 caratteri, senza accenti né \\ ; , : \"","WiFi password: 10 to 40 characters, no accents nor \\ ; , : \""),1);
  if(a===p)return wMsg(T("Le due password devono essere diverse.","The two passwords must be different."),1);
  const K=await SIC.conferma(T("Scrivi la password d'accesso di adesso","Type the current access password"));if(!K)return;
  $("wUsa").disabled=true;wMsg(T("Un momento…","One moment…"));
  const altre=tel.filter(c=>!c.io),fuori=[];
  try{
    // prima si guarda che rispondano tutte e che la password sia giusta, poi si cambia; per ultima questa
    await SIC.manda(K,"","esterna",{s:"",p:"",v:0});
    for(const c of altre)try{await SIC.manda(K,`http://${c.ip}`,"esterna",{s:"",p:"",v:0})}catch(e){throw new Error(T(`${bello(c.nome)} non risponde: non ho cambiato niente.`,`${bello(c.nome)} is not answering: nothing was changed.`))}
    const {s}=await SIC.numero(),o={p,k:SIC.hex(SIC.chiave(s,a))};
    for(const c of altre)try{await SIC.manda(K,`http://${c.ip}`,"password",o)}catch(e){fuori.push(bello(c.nome))}
    await SIC.manda(K,"","password",o);
    localStorage.removeItem("camk");
    wMsg(T("Fatto: le telecamere si riavviano. Tra un minuto ricollegati e rifai l'accesso con la password nuova.","Done: the cameras are restarting. In a minute reconnect and log in with the new password.")+(fuori.length?" "+T("Da riconfigurare (RST 5 volte): ","To set up again (RST 5 times): ")+fuori.join(", "):""),fuori.length);
  }catch(e){wMsg(e.message,1);$("wUsa").disabled=false}
};
estStato();setInterval(estStato,10000);
function orologio(){$("ora").textContent=new Date().toLocaleString(EN?"en-GB":"it-IT",{dateStyle:"full",timeStyle:"short"})}
elenco();prossima();orologio();setInterval(orologio,30000);
</script></body></html>)HTML";

// Pagina di una telecamera mentre si aggiornano data e ora: si riapre da sola quando ha finito
static const char PAGINA_ATTESA[] = R"HTML(<!DOCTYPE html>
<html lang="it"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Telecamera</title>
<style>body{margin:0;background:#121418;color:#eceef2;font:16px/1.4 system-ui,sans-serif}main{max-width:460px;margin:12vh auto;padding:16px;text-align:center}
.bar{height:10px;border-radius:5px;background:#1c1f25;overflow:hidden;margin:18px 0}.bar i{display:block;height:100%;width:0;background:#f0b04f;transition:width .4s}
p{color:#9097a3}a{color:#f0b04f}</style></head><body><main>
<h2 id="t"></h2><div class="bar"><i id="b"></i></div><p id="p"></p><p><a href="/" id="a"></a></p>
</main><script src="/sicurezza.js"></script><script>if(!SIC.tok())SIC.entra()</script>
<script>
const fetch=SIC.f;   // con il gettone; se non vale più si torna alla password
const EN=!/^it\b/i.test(navigator.language||"it"),T=(a,b)=>EN?b:a,$=i=>document.getElementById(i);
$("t").textContent=T("Aggiorno data e ora delle foto","Updating the date and time of the photos");
$("a").textContent=T("Tutte le telecamere","All cameras");
{const t="/api/ora?t="+Math.floor(Date.now()/1000);fetch(t).catch(()=>{});}
function giro(){fetch("/api/stato",{cache:"no-store"}).then(r=>r.json()).then(s=>{const c=s.correzione||{};
  if(s.oraOk&&!c.attiva){location.reload();return}
  $("p").textContent=!s.oraOk?T("Aspetto data e ora…","Waiting for date and time…"):!c.tot?T("Preparo le foto…","Preparing the photos…")
   :T(`Sposto le foto: ${c.fatti} di ${c.tot}`,`Moving the photos: ${c.fatti} of ${c.tot}`);
  $("b").style.width=(c.tot?Math.round(c.fatti*100/c.tot):0)+"%";}).catch(()=>{}).finally(()=>setTimeout(giro,1000))}
giro();
</script></body></html>)HTML";
