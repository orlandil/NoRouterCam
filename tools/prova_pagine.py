# Prova delle pagine vere (lette dai .h) in Chromium, con due telecamere simulate che controllano gettoni, prove e
# messaggi sigillati come il firmware.  Uso: python3 tools/prova_pagine.py [cartella per le schermate]
# (serve: pip install playwright opencv-python-headless; playwright install chromium, oppure CHROMIUM=<eseguibile>)
import hashlib, json, os, re, secrets, sys, tempfile, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs
from playwright.sync_api import sync_playwright
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from prova_cripto import h, apri, ROOT
import cv2

OUT = sys.argv[1] if len(sys.argv) > 1 else tempfile.mkdtemp()
def pagina(f, n):
    return re.search(r"static const char " + n + r'\[\] = R"HTML\((.*?)\)HTML";', open(f"{ROOT}/{f}", encoding="utf-8").read(), re.S)[1]
P = {"/": pagina("src/insieme.h", "PAGINA_INSIEME"), "/cam": pagina("src/pagina.h", "PAGINA"), "/etichetta": pagina("lib/comune/etichetta.h", "PAGINA_ETICHETTA"),
     "/accesso": pagina("src/sicurezza_js.h", "PAGINA_ACCESSO"), "/conf": pagina("src/configura.h", "PAGINA_CONFIGURA")}
JS = pagina("src/sicurezza_js.h", "SICUREZZA_JS")
RETE, WPASS, PW = "Telecamere-casa-lunga-24", "p@ss-della-rete-lunga-quaranta-caratteri", "tre parole a caso"
def kdf(pw): return hashlib.pbkdf2_hmac("sha256", pw.encode(), ("telecamere|" + RETE).encode(), 50000)
K = kdf(PW)
JPG = bytes(cv2.imencode(".jpg", __import__("numpy").full((60, 80, 3), 120, "uint8"))[1])
visti, numeri, conf = [], set(), {"fase": "attesa", "msg": ""}   # visti = (telecamera, azione, dati) accettati
def firma(d): return h(h(K, b"gettone"), d.encode()).hex()[:32]


class S(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def di(self, b, st=200, t="application/json"):
        b = b.encode() if isinstance(b, str) else b if isinstance(b, bytes) else json.dumps(b).encode()
        self.send_response(st); self.send_header("Content-Type", t); self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
    def ok(self, q):
        g = q.get("k", [""])[0]
        if len(g) == 56 and firma(g[:24]) == g[24:]: return True
        self.di("da fare l'accesso", 401); return False
    def prova(self, q, az):
        n = q.get("n", [""])[0]
        if n in numeri and h(h(K, b"accesso"), f"{az}|{n}".encode()).hex() == q.get("p", [""])[0]: numeri.discard(n); return True
        self.di("password sbagliata", 403); return False
    def do_GET(self):
        u = urlparse(self.path); q = parse_qs(u.query); io = self.server.server_address[0]
        if u.path in P: return self.di(P[u.path], t="text/html; charset=utf-8")
        if u.path == "/sicurezza.js": return self.di(JS, t="text/javascript; charset=utf-8")
        if u.path == "/api/accesso":
            n = secrets.token_hex(16); numeri.add(n); return self.di({"n": n, "s": RETE})
        if u.path == "/api/configura": conf.update(conf.pop("poi", {})); return self.di(conf)
        if not self.ok(q): return
        if u.path == "/foto.jpg": return self.di(JPG, t="image/jpeg")
        if u.path == "/api/telecamere":
            return self.di([{"nome": n, "ip": f"127.0.0.{i}:{PORTA}", "mac": str(i), "capo": False, "io": io.endswith(str(i)), "pronta": True} for i, n in ((1, "ingresso"), (2, "giardino"))])
        if u.path == "/api/esterna": return self.di({"es": "", "ev": 0, "errore": "", "attiva": False, "rete": RETE, "estranea": True})
        if u.path == "/api/reti": return self.di([{"s": "CasaMia", "r": -50, "c": True}])
        if u.path == "/api/stato":
            return self.di({"ip": io, "rete": RETE, "retePass": WPASS, "capoIp": "192.168.4.1", "capo": False, "esterna": "CasaMia", "nome": "", "nomeVisibile": "giardino", "oraOk": True, "correzione": {"attiva": False, "fatti": 0, "tot": 0},
              "ora": int(time.time()), "uptime": 9, "sd": {"ok": True, "totale": 100, "usata": 1}, "cancella": {"attiva": False, "file": 0}, "salvate": 1, "flash": True, "camera": {"ok": True, "psram": True},
              "cfg": {"intervallo": 60, "giorni": 0, "risoluzione": 9, "qualita": 12, "capovolta": 0, "specchiata": 0}, "reg": {}, "mov": {"attivo": 0, "sens": 6, "durata": 30, "fps": 2, "zona": "ffffffffffff"}, "movimento": {}})
        if u.path == "/api/ora": return self.di({"ok": True})
        self.di([])
    def do_POST(self):
        u = urlparse(self.path); q = parse_qs(u.query); b = self.rfile.read(int(self.headers["Content-Length"])).decode("latin1"); io = self.server.server_address[0]
        if u.path == "/api/accesso":
            if not self.prova({"n": [b[:32]], "p": [b[32:]]}, "entra"): return
            d = f"{int(time.time()):08x}" + secrets.token_hex(8); return self.di({"k": d + firma(d)})
        if u.path == "/api/configura":
            d = json.loads(b.encode("latin1")); visti.append((io, "configura", d))
            if not d["nuovo"] and not d["forza"]: conf.update(fase="nontrovata")
            else: conf.update(fase="prova", poi={"fase": "fatto"})
            return self.di({k: conf[k] for k in ("fase", "msg")})
        if u.path in ("/api/esterna", "/api/password"):
            az, n = u.path[5:], b[:32]; t = n in numeri and apri(h(K, b"pagina"), f"{az}|{n}".encode(), b[32:]); numeri.discard(n)
            if not t: return self.di("password sbagliata", 403)
            visti.append((io, az, json.loads(t))); return self.di({"ok": True})
        if not self.ok(q) or not self.prova(q, u.path[5:]): return
        visti.append((io, u.path[5:], len(b))); self.di({"ok": True})


srv = [ThreadingHTTPServer(("127.0.0.1", 0), S)]; PORTA = srv[0].server_port
srv.append(ThreadingHTTPServer(("127.0.0.2", PORTA), S))
for s in srv: threading.Thread(target=s.serve_forever, daemon=True).start()
A, B = f"http://127.0.0.1:{PORTA}", f"http://127.0.0.2:{PORTA}"
errori = []
def presi(az): return [(i, d) for i, a, d in visti if a == az and not (az == "esterna" and d["v"] == 0)]
def bene(c, t): print(("ok   " if c else "NO   ") + t); c or errori.append(t)

with sync_playwright() as pw:
    br = pw.chromium.launch(executable_path=os.environ.get("CHROMIUM") or None); cx = br.new_context(locale="it-IT", viewport={"width": 420, "height": 900}); cx.set_default_timeout(8000)
    pg = cx.new_page(); js = []
    def ascolta(p): p.on("pageerror", lambda e: js.append(str(e)))
    cx.on("page", ascolta); ascolta(pg)
    def conferma(p, s): p.fill("dialog:last-of-type input", s); p.click("dialog:last-of-type button[value=s]")
    pg.goto(A + "/", wait_until="commit"); pg.wait_for_url("**/accesso*"); bene(True, "senza accesso si finisce alla password")
    pg.fill("#p", "password sbagliata"); pg.click("#b"); pg.wait_for_function("document.querySelector('#m').textContent"); bene(pg.inner_text("#m") == "password sbagliata", "password sbagliata rifiutata")
    pg.screenshot(path=OUT + "/accesso.png")
    # stesse chiavi e stessi sigilli di Python
    k = "00ff" * 16; iv = "07" * 16
    v = pg.evaluate("([p,s,k,iv])=>{const u=x=>Uint8Array.from(x.match(/../g).map(y=>parseInt(y,16)));return[SIC.hex(SIC.chiave(s,p)),[0,1,31,32,33,200].map(n=>SIC.sigilla(u(k),'x|1','è'.repeat(n),u(iv))),Array.from({length:150},(_,n)=>SIC.hex(SIC.sha('q'.repeat(n))))]}", ["però però però", RETE, k, iv])
    from prova_cripto import sigilla
    bene(v[0] == kdf("però però però").hex() and v[1] == [sigilla(h(bytes.fromhex(k), b"pagina"), b"x|1", ("è" * n).encode(), bytes.fromhex(iv)) for n in (0, 1, 31, 32, 33, 200)]
         and v[2] == [hashlib.sha256(b"q" * n).hexdigest() for n in range(150)], "JavaScript uguale a Python")
    t0 = time.time(); pg.fill("#p", PW); pg.click("#b"); pg.wait_for_url(A + "/"); print(f"     accesso in {time.time() - t0:.1f} s")
    pg.wait_for_function("[...document.querySelectorAll('a.t img')].filter(i=>i.src.startsWith('blob:')).length===2"); bene(True, "anteprime di tutte e due le telecamere")
    bene(pg.is_visible("#estr"), "avviso di una telecamera con altra password")
    pg.click("#setB"); pg.wait_for_function("document.querySelector('#pRete').options.length>1"); pg.screenshot(path=OUT + "/insieme.png", full_page=True)
    pg.fill("#pPass", "password di casa"); pg.click("#pUsa"); conferma(pg, "sbagliata del tutto"); pg.wait_for_function("document.querySelector('#pMsg').className.includes('err')")
    bene(not presi("esterna"), "rete di casa: con la password sbagliata non cambia niente")
    pg.click("#pUsa"); conferma(pg, PW); pg.wait_for_selector("#pMsg a")
    bene([(i, d["s"], d["p"]) for i, d in presi("esterna")] == [(i, "CasaMia", "password di casa") for i in ("127.0.0.2", "127.0.0.1")], "rete di casa mandata sigillata a tutte, per ultima a questa")
    pg.click("a.t:has-text('Giardino')"); pg.wait_for_url(B + "/cam"); pg.wait_for_function("document.querySelector('#titolo').textContent==='giardino'")
    bene("#" not in pg.url, "pagina della telecamera senza rifare l'accesso, gettone tolto dall'indirizzo")
    chieste = []; pg.on("request", lambda r: chieste.append(r.url))
    pg.goto(A + "/"); pg.wait_for_timeout(13000); n1, chieste[:] = [sum(f"127.0.0.{i}:{PORTA}/foto.jpg" in u for u in chieste) for i in (1, 2)], []
    pg.goto(B + "/cam"); pg.wait_for_timeout(13000); n2 = sum("/foto.jpg" in u for u in chieste)
    bene(all(3 <= n <= 5 for n in n1 + [n2]) and not any("/stream" in u for u in chieste), f"calma: un fotogramma ogni 3 s circa con la rete buona ({n1}, {n2} in 13 s) e nessuna diretta non chiesta")
    pg.click("#bLive"); pg.wait_for_timeout(300); bene(any(":81/stream" in u for u in chieste), "diretta solo con il suo tasto")
    pg.click("#setBtn"); pg.screenshot(path=OUT + "/cam.png")
    pg.evaluate("setGo&&document.querySelector('#uBtn')&&0"); bin_ = OUT + "/f.bin"; open(bin_, "wb").write(b"\xe9" * 5000)
    pg.set_input_files("#uFile", bin_); pg.evaluate("document.querySelector('#uBtn').click()"); conferma(pg, PW)
    pg.wait_for_function("document.querySelector('#uInfo').textContent.startsWith('Aggiornata')"); bene(presi("ota") == [("127.0.0.2", 5000)], "aggiornamento con conferma")
    pg.evaluate("document.querySelector('#fBtn').click();document.querySelector('#fBtn').click()"); conferma(pg, PW)
    pg.wait_for_function("document.querySelector('#fInfo').textContent.startsWith('Fatto')"); bene(len(presi("fabbrica")) == 1, "impostazioni di fabbrica con conferma")
    pg.goto(A + "/etichetta"); pg.wait_for_selector("#q1 svg"); pg.set_viewport_size({"width": 900, "height": 700}); pg.evaluate("document.querySelector('#e').style.zoom=2")
    pg.locator("#q1").screenshot(path=OUT + "/qr.png"); letto = cv2.QRCodeDetector().detectAndDecode(cv2.imread(OUT + "/qr.png"))[0]
    bene(letto == f"WIFI:T:WPA;S:{RETE};P:{WPASS};;", f"QR con nome e password lunghi al massimo ({letto})")
    pg.set_viewport_size({"width": 420, "height": 900}); pg.goto(A + "/"); pg.click("#setB"); pg.wait_for_function("tel.length===2")
    pg.fill("#wA", "nuova password"); pg.fill("#wP", "wifi nuova 1"); pg.click("#wUsa"); conferma(pg, PW); pg.wait_for_function("document.querySelector('#wMsg').textContent.startsWith('Fatto')")
    bene(presi("password") == [(i, {"p": "wifi nuova 1", "k": kdf("nuova password").hex()}) for i in ("127.0.0.2", "127.0.0.1")], "cambio password a tutte")
    pg.goto(A + "/", wait_until="commit"); pg.wait_for_url("**/accesso*"); bene(True, "dopo il cambio si rifà l'accesso")
    pg.goto(A + "/conf"); pg.click("#bA"); pg.fill("#s", RETE); pg.fill("#p", WPASS); pg.fill("#a", PW); pg.click("#b"); pg.wait_for_selector("#forza:visible"); pg.screenshot(path=OUT + "/configura.png")
    pg.click("#forza"); pg.wait_for_selector("#ok:visible"); d = presi("configura")[-1][1]; bene((d["nuovo"], d["s"], d["p"], d["a"]) == (False, RETE, WPASS, PW), "prima accensione: aggiunta alle altre")
    bene(not js, f"nessun errore JavaScript {js[:3]}")
    br.close()
print("schermate in", OUT); sys.exit(1 if errori else 0)
