// NoRouterCam — prima accensione (configura.cpp) e la sua pagina.
#pragma once
#ifndef CONF_RETE
#define CONF_RETE "Camera-Setup"     // + le ultime 4 cifre del MAC
#endif
#ifndef CONF_PASS
#define CONF_PASS "camera-setup"     // la sanno tutti (è nel README): la rete c'è solo finché non si configura
#endif
void configuraBegin();
void configuraPoll();

static const char PAGINA_CONFIGURA[] = R"HTML(<!DOCTYPE html>
<html lang="it"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>NoRouterCam</title>
<style>*{box-sizing:border-box}[hidden]{display:none!important}body{margin:0;background:#121418;color:#eceef2;font:16px/1.45 system-ui,sans-serif}main{max-width:460px;margin:0 auto;padding:18px}
h1{font-size:22px}p,small{color:#9097a3}label{display:block;margin:16px 0 4px;font-weight:600}small{display:block;margin-top:4px}
input,button{width:100%;font:inherit;padding:13px;border-radius:10px;border:1px solid #343b46;background:#1c1f25;color:#eceef2}
button{margin-top:12px;cursor:pointer}.pri{background:#f0b04f;color:#16181c;border:0;font-weight:600}#m{color:#ff7a6b}#ok p{color:#eceef2}
label.v{display:flex;gap:10px;align-items:center;font-weight:400}label.v input{width:20px;height:20px}</style></head><body><main>
<h1 id="t"></h1>
<div id="uno"><p id="d"></p><button class="pri" id="bN"></button><button id="bA"></button></div>
<form id="f" hidden><p id="fd"></p>
<label for="s" id="lS"></label><input id="s" maxlength="24" autocomplete="off" autocapitalize="none">
<label for="p" id="lP"></label><input id="p" type="password" maxlength="40" autocomplete="off"><small id="sP"></small>
<label for="a" id="lA"></label><input id="a" type="password" maxlength="64" autocomplete="off"><small id="sA"></small>
<label class="v"><input type="checkbox" id="v"><span id="lV"></span></label>
<p id="m"></p><button class="pri" id="b"></button><button type="button" id="forza" hidden></button><button type="button" id="ind"></button></form>
<div id="ok" hidden><p id="okT"></p></div>
</main><script>
const EN=!/^it\b/i.test(navigator.language||"it"),T=(a,b)=>EN?b:a,$=i=>document.getElementById(i);
const ERR={"nome della rete: da 1 a 24 caratteri":"network name: 1 to 24 characters","caratteri non permessi nella rete: accenti \\ ; , : \"":"characters not allowed in the network: accents \\ ; , : \"",
"password della rete: da 10 a 40 caratteri":"network password: 10 to 40 characters","password d'accesso: almeno 10 caratteri":"access password: at least 10 characters","le due password devono essere diverse":"the two passwords must be different",
"la password della rete non è giusta":"the network password is not right","la password d'accesso non è giusta":"the access password is not right","la telecamera principale non risponde: riprova":"the main camera is not answering: try again",
"una rete con questo nome c'è già: cambia nome, o scegli di aggiungerla alle altre":"a network with this name already exists: change the name, or choose to add it to the others","memoria non scritta: riprova":"memory not written: try again"};
let nuovo=true;
$("t").textContent=T("Telecamera nuova","New camera");$("d").textContent=T("È la prima, o ne hai già altre accese?","Is it the first one, or do you already have others running?");
$("bN").textContent=T("È la prima telecamera","It is the first camera");$("bA").textContent=T("Aggiungila alle altre","Add it to the others");
$("lS").textContent=T("Nome della rete","Network name");$("lP").textContent=T("Password della rete WiFi","WiFi network password");$("sP").textContent=T("Per collegare il telefono alle telecamere. Almeno 10 caratteri.","To connect the phone to the cameras. At least 10 characters.");
$("lA").textContent=T("Password d'accesso","Access password");$("sA").textContent=T("Per vedere le immagini e cambiare le impostazioni. Diversa dall'altra, almeno 10 caratteri: vanno bene tre o quattro parole a caso.","To see the pictures and change the settings. Different from the other one, at least 10 characters: three or four random words are fine.");
$("lV").textContent=T("Mostra le password","Show the passwords");$("ind").textContent=T("Indietro","Back");$("forza").textContent=T("Continua lo stesso","Continue anyway");
function apri(n){nuovo=n;$("uno").hidden=true;$("f").hidden=false;$("m").textContent="";$("forza").hidden=true;
 $("fd").textContent=n?T("Scegli il nome della rete e due password. Scrivile da qualche parte: servono per aggiungere altre telecamere.","Choose the network name and two passwords. Write them down: you need them to add more cameras."):T("Scrivi gli stessi dati delle altre telecamere, che devono essere accese.","Type the same data as the other cameras, which must be on.");
 if(n&&!$("s").value)$("s").value="NoRouterCam-"+[...crypto.getRandomValues(new Uint8Array(2))].map(x=>x.toString(16).padStart(2,"0")).join("");
 if(!n&&/^NoRouterCam-[0-9a-f]{4}$/.test($("s").value))$("s").value="";$("b").textContent=n?T("Crea la rete","Create the network"):T("Aggiungi","Add")}
$("bN").onclick=()=>apri(true);$("bA").onclick=()=>apri(false);$("ind").onclick=()=>{$("f").hidden=true;$("uno").hidden=false};
$("v").onchange=()=>{$("p").type=$("a").type=$("v").checked?"text":"password"};
function invia(forza){$("b").disabled=true;$("forza").hidden=true;$("m").textContent=T("Un momento…","One moment…");
 fetch("/api/configura",{method:"POST",body:JSON.stringify({nuovo,forza,s:$("s").value,p:$("p").value,a:$("a").value})}).then(r=>r.json()).then(vedi).catch(()=>setTimeout(chiedi,1000))}
function chiedi(){fetch("/api/configura",{cache:"no-store"}).then(r=>r.json()).then(vedi).catch(()=>setTimeout(chiedi,1000))}
function vedi(x){if(x.fase==="prova"){setTimeout(chiedi,700);return}$("b").disabled=false;
 if(x.fase==="fatto"){$("f").hidden=true;$("ok").hidden=false;$("okT").textContent=T(`Fatto: la telecamera si riavvia. Tra mezzo minuto collega il telefono alla rete «${$("s").value}» (o alla rete di casa, se le altre sono lì): la pagina si apre da sola, altrimenti apri http://192.168.4.1`,`Done: the camera is restarting. In half a minute connect the phone to the network “${$("s").value}” (or to the home network, if the others are there): the page opens by itself, otherwise open http://192.168.4.1`);return}
 if(x.fase==="nontrovata"){$("forza").hidden=false;$("m").textContent=T("Non trovo questa rete. Controlla il nome e che le altre siano accese. Se le altre sono sulla rete WiFi di casa è normale: controlla bene i dati e continua.","I can't find this network. Check the name and that the others are on. If the others are on the home WiFi this is normal: check the data carefully and continue.");return}
 $("m").textContent=T(x.msg,ERR[x.msg]||x.msg)}
$("f").onsubmit=e=>{e.preventDefault();invia(false)};$("forza").onclick=()=>invia(true);
</script></body></html>)HTML";
