// NoRouterCam — /sicurezza.js: accesso delle pagine, uguale a lib/comune/cripto.h e sicurezza.cpp. SHA-256 è scritto qui
// perché su http (senza certificato) i browser non danno crypto.subtle. PAGINA_ACCESSO: la password, su /accesso.
#pragma once

static const char SICUREZZA_JS[] = R"HTML(const SIC=(()=>{
const fetch=window.fetch.bind(window);   // le pagine chiamano fetch la versione con il gettone
const en=()=>{const l=localStorage.getItem("lang");return l?l==="en":!/^it\b/i.test(navigator.language||"it")},T=(a,b)=>en()?b:a;
const te=new TextEncoder(),by=s=>typeof s==="string"?te.encode(s):s,cat=(...a)=>{a=a.map(by);const r=new Uint8Array(a.reduce((n,x)=>n+x.length,0));let i=0;for(const x of a){r.set(x,i);i+=x.length}return r};
const hex=b=>[...b].map(x=>x.toString(16).padStart(2,"0")).join("");
// costanti di SHA-256: radici quadrate e cubiche dei primi 64 numeri primi
const KK=new Int32Array(64),H0=new Int32Array(8);{let n=2,c=0;const fr=x=>(x-Math.floor(x))*4294967296|0;for(;c<64;n++){let p=1;for(let d=2;d*d<=n;d++)if(n%d===0){p=0;break}if(p){if(c<8)H0[c]=fr(Math.sqrt(n));KK[c++]=fr(Math.cbrt(n))}}}
const W=new Int32Array(64);
function bl(h,p,o){
 for(let i=0;i<16;i++,o+=4)W[i]=p[o]<<24|p[o+1]<<16|p[o+2]<<8|p[o+3];
 for(let i=16;i<64;i++){const a=W[i-15],b=W[i-2];W[i]=W[i-16]+W[i-7]+((a>>>7|a<<25)^(a>>>18|a<<14)^a>>>3)+((b>>>17|b<<15)^(b>>>19|b<<13)^b>>>10)|0}
 let [a,b,c,d,e,f,g,k]=h;
 for(let i=0;i<64;i++){const x=k+((e>>>6|e<<26)^(e>>>11|e<<21)^(e>>>25|e<<7))+(e&f^~e&g)+KK[i]+W[i]|0,y=((a>>>2|a<<30)^(a>>>13|a<<19)^(a>>>22|a<<10))+(a&b^a&c^b&c)|0;k=g;g=f;f=e;e=d+x|0;d=c;c=b;b=a;a=x+y|0}
 h[0]+=a;h[1]+=b;h[2]+=c;h[3]+=d;h[4]+=e;h[5]+=f;h[6]+=g;h[7]+=k}
// continua da uno stato (h, dopo "prima" byte già passati) e chiude
function fine(h,m,prima){h=h.slice();const n=m.length,t=new Uint8Array((n+9+63>>6)*64);t.set(m);t[n]=128;const b=(prima+n)*8;t[t.length-4]=b>>>24;t[t.length-3]=b>>>16;t[t.length-2]=b>>>8;t[t.length-1]=b;
 for(let o=0;o<t.length;o+=64)bl(h,t,o);const r=new Uint8Array(32);for(let i=0;i<32;i++)r[i]=h[i>>2]>>>24-8*(i&3);return r}
const sha=m=>fine(H0,by(m),0);
function hm(k){k=by(k);if(k.length>64)k=sha(k);const x=new Uint8Array(64),y=new Uint8Array(64);x.set(k);y.set(k);for(let i=0;i<64;i++){x[i]^=54;y[i]^=92}
 const a=H0.slice(),b=H0.slice();bl(a,x,0);bl(b,y,0);return m=>fine(b,fine(a,m,64),64)}
const hmac=(k,m)=>hm(k)(by(m));
function pbkdf2(p,s,n){const f=hm(p);let u=f(cat(s,new Uint8Array([0,0,0,1])));const r=u.slice();while(--n){u=f(u);for(let i=0;i<32;i++)r[i]^=u[i]}return r}
const GIRI=50000,chiave=(rete,pw)=>pbkdf2(pw,"telecamere|"+rete,GIRI);
function sigilla(K,ctx,testo,iv){const k=hmac(K,"pagina"),e=hm(hmac(k,"cifra")),d=by(testo).slice();iv=iv||crypto.getRandomValues(new Uint8Array(16));
 for(let i=0,b;i<d.length;i++){if(!(i&31)){const n=i>>5;b=e(cat(iv,new Uint8Array([n>>>24,n>>>16,n>>>8,n])))}d[i]^=b[i&31]}
 const c=cat(iv,d);return hex(c)+hex(hmac(hmac(k,"firma"),cat(ctx,new Uint8Array(1),c)))}
const prova=(K,az,n)=>hex(hmac(hmac(K,"accesso"),az+"|"+n));
// il gettone passa da una telecamera all'altra dopo il # dell'indirizzo, che non va in rete
{const m=/^#k=([0-9a-f]{56})$/.exec(location.hash);if(m){localStorage.setItem("camk",m[1]);history.replaceState(null,"",location.pathname+location.search)}}
const tok=()=>localStorage.getItem("camk")||"";
const q=(u,x="")=>u+(u.includes("?")?"&":"?")+"k="+tok()+x;
function entra(){localStorage.removeItem("camk");location.replace("/accesso?da="+encodeURIComponent(location.pathname))}
const f=(u,o)=>fetch(q(u),o).then(r=>{if(r.status===401)entra();return r});
const numero=(h="",o)=>fetch(h+"/api/accesso",{cache:"no-store",...o}).then(r=>{if(!r.ok)throw Error(r.status);return r.json()});
const ERR={"password sbagliata":"wrong password","troppi tentativi: aspetta":"too many attempts: wait"};
const err=async r=>{const t=await r.text(),m=/^(.*?)( \d+ s)?$/.exec(t);return Error(T(t,(ERR[m[1]]||m[1])+(m[2]||"")))};
// messaggio sigillato a una telecamera (h = "" questa, altrimenti http://ip)
async function manda(K,h,az,o){const c=new AbortController(),t=setTimeout(()=>c.abort(),8000);try{const {n}=await numero(h,{signal:c.signal});
 const r=await fetch(h+"/api/"+az,{method:"POST",body:n+sigilla(K,az+"|"+n,JSON.stringify(o)),signal:c.signal});if(!r.ok)throw await err(r);return r}finally{clearTimeout(t)}}
// richiede la password: null se si annulla, altrimenti K
function conferma(testo){return new Promise(ok=>{const d=document.createElement("dialog");d.style.cssText="background:#1c1f25;color:#eceef2;border:1px solid #343b46;border-radius:14px;max-width:360px;font:16px/1.4 system-ui,sans-serif";
 d.innerHTML='<form method="dialog"><p></p><input type="password" autocomplete="current-password" style="width:100%;box-sizing:border-box;font:inherit;padding:10px;border-radius:8px"><p style="display:flex;gap:10px;margin-bottom:0"><button value="s" style="font:inherit;padding:10px 16px"></button><button value="" type="button" style="font:inherit;padding:10px 16px"></button></p></form>';
 const i=d.querySelector("input"),[a,b]=d.querySelectorAll("button");d.querySelector("p").textContent=testo;i.placeholder=T("Password d'accesso","Access password");a.textContent="OK";b.textContent=T("Annulla","Cancel");b.onclick=()=>d.close("");
 d.onclose=()=>{const p=i.value,s=d.returnValue==="s"&&p;d.remove();if(!s)ok(null);else numero().then(x=>ok(chiave(x.s,p))).catch(()=>ok(null))};document.body.appendChild(d);d.showModal();i.focus()})}
return {T,hex,sha,hmac,pbkdf2,chiave,sigilla,prova,tok,q,f,entra,numero,manda,conferma,err}})();
)HTML";

static const char PAGINA_ACCESSO[] = R"HTML(<!DOCTYPE html>
<html lang="it"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>NoRouterCam</title>
<style>body{margin:0;background:#121418;color:#eceef2;font:16px/1.4 system-ui,sans-serif}form{max-width:360px;margin:12vh auto;padding:16px}
h2{margin:0 0 6px}p{color:#9097a3}input,button{width:100%;box-sizing:border-box;font:inherit;padding:13px;border-radius:10px;border:1px solid #343b46;margin-top:10px}
input{background:#1c1f25;color:#eceef2}button{background:#f0b04f;color:#16181c;border:0;font-weight:600}#m{color:#ff7a6b}</style></head><body>
<form id="f"><h2 id="t"></h2><p id="d"></p><input id="p" type="password" autocomplete="current-password" autofocus><button id="b"></button><p id="m"></p></form>
<script src="/sicurezza.js"></script><script>
const $=i=>document.getElementById(i),T=SIC.T;
$("t").textContent="NoRouterCam";$("d").textContent=T("Password d'accesso (quella scelta alla prima accensione, non quella del WiFi)","Access password (the one chosen at first start, not the WiFi one)");$("b").textContent=T("Entra","Enter");
$("f").onsubmit=async e=>{e.preventDefault();$("b").disabled=true;$("m").textContent="";
 try{const {n,s}=await SIC.numero();await new Promise(r=>setTimeout(r,30));
  const r=await fetch("/api/accesso",{method:"POST",body:n+SIC.prova(SIC.chiave(s,$("p").value),"entra",n)});if(!r.ok)throw await SIC.err(r);
  localStorage.setItem("camk",(await r.json()).k);
  const da=new URLSearchParams(location.search).get("da")||"/";location.replace(/^\/(?![\/\\])/.test(da)?da:"/")}
 catch(x){$("m").textContent=x.message}$("b").disabled=false};
</script></body></html>)HTML";
