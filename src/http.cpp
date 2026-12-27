// NoRouterCam — server HTTP (esp_http_server: la diretta gira nel task del server sulla porta 81,
// così pagina, foto e archivio sulla porta 80 restano sempre disponibili).
//
// Porta 80 (tutte le risposte hanno Access-Control-Allow-Origin: *: la pagina d'insieme sul capo legge le altre):
//   /                     pagina d'insieme (sul capo e, sulla rete di casa, su tutte; sulle altre rimanda al capo)
//   /cam                  pagina di questa telecamera
//   /etichetta            etichetta da stampare: QR della rete e della pagina d'insieme, con i dati scritti in chiaro
//   /api/telecamere       JSON: le telecamere della rete [{nome, ip, mac, capo}] (solo il capo le conosce tutte)
//   /accesso, /sicurezza.js   pagina della password e codice d'accesso delle pagine
//   GET /api/accesso      numero usa e getta {n, s: nome della rete}; POST numero+prova: gettone {k}
//   POST /api/ciao        (tra telecamere, sigillato) "ci sono", con ora e rete di casa scelta (vince la più nuova)
//   GET /api/esterna      rete di casa: {es, ev, attiva, errore}; POST (sigillato) {s, p, v} la sceglie
//   POST /api/password    (sigillato) {p, k} cambia le password
//   /api/reti             reti WiFi intorno [{s, r, c}], per sceglierla
//   /api/ora?t=<secondi>  ora dal telefono o dal PC che apre la pagina (senza internet non c'è altro modo)
//   /api/nome?v=giardino  nome scelto (vuoto = telecamera-xxxx con le cifre del MAC)
//   /foto.jpg             foto adesso
//   /api/stato            JSON: rete, ora, microSD, impostazioni, foto salvate
//   /api/config?intervallo=60&giorni=30&risoluzione=9&qualita=12&capovolta=0   (solo i parametri da cambiare)
//   /api/giorni           ["20261126", ...]        /api/ore?giorno=20261126   [{"ora":"20","n":60}, ...]
//   /api/foto?giorno=20261126&ora=20   ["201500", ...]   /sd/20261126/20/201500.jpg   la foto salvata
//   /api/eventi?giorno=20261126   [{"ora":"143022","n":40}, ...]   movimenti del giorno (dal più recente)
//   /api/evento?giorno=20261126&ora=143022   ["000", ...]   /sd/20261126/EV/143022/000.jpg   foto della raffica
//   /api/movimento        JSON: in corso, livello attuale e soglia (% della zona), per la taratura
//   /api/config?mov=1&sens=6&durata=30&fps=2&zona=<12 cifre esadecimali>   impostazioni del movimento
//   /api/flash?on=1       flash acceso/spento
//   /api/log              ultimi messaggi del firmware e dei driver (diagnostica senza cavo)
//   /api/log?sd=1         log completo sulla microSD (/log.txt, con data e ora); ?sd=vecchio il file precedente
//   Tutte le API vogliono ?k=<gettone>; ota e fabbrica anche &n=<numero>&p=<prova> (vedi sicurezza.h)
//   POST /api/ota         nuovo firmware (corpo = firmware.bin della telecamera)
//   qualsiasi altro indirizzo: sul capo porta alla pagina d'insieme (portale: il telefono la apre da solo)
// Porta 81:
//   /stream               diretta MJPEG (un solo spettatore alla volta, al massimo 10 minuti per collegamento)
#include "camera.h"
#include <esp_http_server.h>
#include <WiFi.h>
#include <SD_MMC.h>
#include <Update.h>
#include <ArduinoJson.h>
#include "pagina.h"
#include "insieme.h"
#include "etichetta.h"
#include "riavvio.h"
#include "annuncio.h"
#include "cripto.h"
#include "sicurezza_js.h"
#include <lwip/sockets.h>   // dopo Arduino: prima, INADDR_NONE non compila

#define STREAM_MAX_MS (10UL * 60000)

static httpd_handle_t web = nullptr, streamSrv = nullptr;
static volatile bool streaming = false;

// ============================================================
// Utilità
// ============================================================
static String urlDecode(const char* s) {
  String out;
  for (; *s; s++) {
    if (*s == '+') out += ' ';
    else if (*s == '%' && s[1] && s[2]) {
      char h[3] = {s[1], s[2], 0};
      out += (char)strtol(h, nullptr, 16);
      s += 2;
    } else out += *s;
  }
  return out;
}

static String param(const char* q, const char* key) {
  char v[200];   // una password di 64 caratteri, codificata, può arrivare a 192
  if (!q || httpd_query_key_value(q, key, v, sizeof(v)) != ESP_OK) return "";
  return urlDecode(v);
}

static String query(httpd_req_t* r, const char* key) {
  char q[256];
  if (httpd_req_get_url_query_str(r, q, sizeof(q)) != ESP_OK) return "";
  return param(q, key);
}

static void common(httpd_req_t* r) {
  httpd_resp_set_hdr(r, "Access-Control-Allow-Origin", "*");
}

// Gettone di chi è entrato (/api/accesso), sempre nell'indirizzo e mai in un cookie: così un altro sito aperto nello
// stesso browser non può comandare le telecamere
static bool auth(httpd_req_t* r) {
  if (sicGettoneOk(query(r, "k"))) return true;
  common(r);
  httpd_resp_set_status(r, "401 Unauthorized");
  httpd_resp_sendstr(r, "da fare l'accesso");
  return false;
}

bool leggiCorpo(httpd_req_t* r, size_t max, String& out) {
  if (!r->content_len || r->content_len > max || !out.reserve(r->content_len)) return false;
  char b[256];
  size_t resta = r->content_len;
  int vuoti = 0;
  while (resta) {
    int n = httpd_req_recv(r, b, std::min(resta, sizeof(b)));
    if (n == HTTPD_SOCK_ERR_TIMEOUT && ++vuoti < 3) continue;
    if (n <= 0) return false;
    out.concat(b, n);
    resta -= n;
  }
  return true;
}

static esp_err_t sendJson(httpd_req_t* r, const String& s) {
  common(r);
  httpd_resp_set_type(r, "application/json");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  return httpd_resp_send(r, s.c_str(), s.length());
}

static esp_err_t sendError(httpd_req_t* r, const char* status, const char* msg) {
  common(r);
  httpd_resp_set_status(r, status);
  return httpd_resp_sendstr(r, msg);
}

// IP di chi chiede (per l'elenco del capo: non ci si fida di quello che dice)
static uint32_t ipDiChi(httpd_req_t* r) {
  sockaddr_in6 a = {};
  socklen_t n = sizeof(a);
  if (getpeername(httpd_req_to_sockfd(r), (sockaddr*)&a, &n)) return 0;
  return a.sin6_family == AF_INET ? ((sockaddr_in*)&a)->sin_addr.s_addr : a.sin6_addr.un.u32_addr[3];
}

// Password sbagliata: si conta (dopo 5 si aspetta). 403 e non 401: il gettone può essere buono
static esp_err_t sbagliata(httpd_req_t* r) {
  sicEsito(ipDiChi(r), false);
  return sendError(r, "403 Forbidden", "password sbagliata");
}
static bool troppi(httpd_req_t* r) {
  uint32_t s = sicAttesa(ipDiChi(r));
  if (!s) return false;
  sendError(r, "429 Too Many Requests", ("troppi tentativi: aspetta " + String(s) + " s").c_str());
  return true;
}
// Azione che richiede di nuovo la password: ?n=<numero>&p=<prova>
static bool confermata(httpd_req_t* r, const char* azione) {
  if (!auth(r) || troppi(r)) return false;
  if (sicProva(query(r, "n"), azione, query(r, "p"))) { sicEsito(ipDiChi(r), true); return true; }
  sbagliata(r);
  return false;
}
// POST sigillata da una pagina: numero (32 cifre) + messaggio
static bool sigillata(httpd_req_t* r, const char* azione, JsonDocument& d) {
  if (troppi(r)) return false;
  String c, t;
  if (!leggiCorpo(r, 2048, c) || c.length() < 128) { sendError(r, "400 Bad Request", "dati non validi"); return false; }
  std::string n(c.c_str(), 32);
  if (!sicNumeroUsa(n)) { sendError(r, "409 Conflict", "richiesta scaduta: riprova"); return false; }
  if (!sicApri(SIC_PAGINA, std::string(azione) + "|" + n, c.c_str() + 32, t)) { sbagliata(r); return false; }
  sicEsito(ipDiChi(r), true);
  if (deserializeJson(d, t)) { sendError(r, "400 Bad Request", "dati non validi"); return false; }
  return true;
}
static esp_err_t pagina(httpd_req_t* r, const char* html) {
  httpd_resp_set_type(r, "text/html; charset=utf-8");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  httpd_resp_set_hdr(r, "Referrer-Policy", "no-referrer");
  httpd_resp_set_hdr(r, "X-Frame-Options", "DENY");
  return httpd_resp_sendstr(r, html);
}

// ============================================================
// Pagine e foto
// ============================================================
// Sulle telecamere che non sono il capo la pagina d'insieme è sul capo
static esp_err_t vaiAlCapo(httpd_req_t* r) {
  httpd_resp_set_status(r, "302 Found");
  httpd_resp_set_hdr(r, "Location", "http://" CAPO_IP "/");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  return httpd_resp_send(r, nullptr, 0);
}

// Sulla rete di casa la dà ognuna (http://noroutercam.local è una di loro)
static esp_err_t hRoot(httpd_req_t* r) {
  if (!gruppoCapo() && !gruppoEsternaAttiva()) return vaiAlCapo(r);
  return pagina(r, PAGINA_INSIEME);
}

// Portale: i telefoni e i PC che entrano nella rete chiedono un loro indirizzo (connectivitycheck, captive.apple.com,
// msftconnecttest...): il DNS del capo li manda qui e qui si rimandano alla pagina d'insieme, che si apre da sola
static esp_err_t hAltro(httpd_req_t* r) {
  char h[64] = "";
  httpd_req_get_hdr_value_str(r, "Host", h, sizeof(h));
  if (gruppoCapo() && !strcmp(h, CAPO_IP)) return hRoot(r);
  if (gruppoEsternaAttiva()) return sendError(r, "404 Not Found", "non c'è");
  return vaiAlCapo(r);
}

// Finché l'ora non è vera o le foto si stanno correggendo la pagina non si apre (archivio a metà): pagina d'attesa,
// che dà l'ora e si riapre da sola
static esp_err_t hCam(httpd_req_t* r) {
  return pagina(r, oraVera() && !correzioneInCorso() ? PAGINA : PAGINA_ATTESA);
}

static esp_err_t hFoto(httpd_req_t* r) {
  if (!auth(r)) return ESP_OK;
  camera_fb_t* fb = camGrab();
  if (!fb) return sendError(r, "503 Service Unavailable", "foto non riuscita");
  common(r);
  httpd_resp_set_type(r, "image/jpeg");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  esp_err_t e = httpd_resp_send(r, (const char*)fb->buf, fb->len);
  camRelease(fb);
  return e;
}

static esp_err_t hStream(httpd_req_t* r) {
  if (!auth(r)) return ESP_OK;
  if (streaming) return sendError(r, "503 Service Unavailable", "diretta gia' in uso");
  streaming = true;
  common(r);
  httpd_resp_set_type(r, "multipart/x-mixed-replace;boundary=enhframe");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  uint32_t t0 = millis();
  esp_err_t e = ESP_OK;
  char head[96];
  while (e == ESP_OK && millis() - t0 < STREAM_MAX_MS) {
    camera_fb_t* fb = camGrab();
    if (!fb) { e = ESP_FAIL; break; }
    int n = snprintf(head, sizeof(head), "\r\n--enhframe\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n",
                     (unsigned)fb->len);
    e = httpd_resp_send_chunk(r, head, n);
    if (e == ESP_OK) e = httpd_resp_send_chunk(r, (const char*)fb->buf, fb->len);
    camRelease(fb);
  }
  streaming = false;
  return ESP_OK;  // collegamento chiuso dallo spettatore o tempo scaduto
}

// ============================================================
// API
// ============================================================
static String statoJson() {
  JsonDocument d;
  d["ip"] = gruppoCapo() ? String(CAPO_IP) : WiFi.localIP().toString();
  d["rete"] = RETE_NOME;
  d["retePass"] = RETE_PASS;
  d["capoIp"] = CAPO_IP;
  d["capo"] = gruppoCapo();
  d["collegata"] = gruppoCollegata();
  if (gruppoEsternaAttiva()) d["esterna"] = WiFi.SSID();   // sulla rete di casa
  if (gruppoRssi()) d["rssi"] = gruppoRssi();
  d["indirizzo"] = String(annuncioUnico) + ".local";
  d["nome"] = (const char*)annuncioScelto;
  d["nomeVisibile"] = nomeVisibile();
  d["oraOk"] = oraVera();   // false = ora provvisoria
  {
    uint32_t f, t;
    correzioneAvanzamento(f, t);
    JsonObject c = d["correzione"].to<JsonObject>();
    c["attiva"] = correzioneInCorso();
    c["fatti"] = f;
    c["tot"] = t;
  }
  d["ora"] = (uint32_t)time(nullptr);
  d["uptime"] = millis() / 1000;
  JsonObject sd = d["sd"].to<JsonObject>();
  sd["ok"] = sdPronta();
  sd["totale"] = (uint32_t)(sdTotale() >> 20);
  sd["usata"] = (uint32_t)(sdUsata() >> 20);
  if (!sdPronta()) sd["errore"] = sdErrore();
  sdInfoJson(sd);
  cancellaJson(d["cancella"].to<JsonObject>());
  d["salvate"] = fotoSalvate();
  d["ultima"] = ultimaFoto();
  d["diretta"] = (bool)streaming;
#ifdef CAM_RGB_PIN
  d["flash"] = true;  // LED RGB in bianco
#else
  d["flash"] = FLASH_LED >= 0;
#endif
  camStatoJson(d["camera"].to<JsonObject>());
  JsonObject c = d["cfg"].to<JsonObject>();
  c["intervallo"] = cfg.intervallo;
  c["giorni"] = cfg.giorni;
  c["risoluzione"] = cfg.risoluzione;
  c["qualita"] = cfg.qualita;
  c["capovolta"] = cfg.capovolta;
  c["specchiata"] = cfg.specchiata;
  camRegJson(d["reg"].to<JsonObject>());
  JsonObject m = d["mov"].to<JsonObject>();
  m["attivo"] = mcfg.attivo;
  m["sens"] = mcfg.sensibilita;
  m["durata"] = mcfg.durata;
  m["fps"] = mcfg.fps;
  char z[17];
  snprintf(z, sizeof(z), "%012llx", (unsigned long long)(mcfg.zona ? mcfg.zona : MOV_ZONA_TUTTA));
  m["zona"] = z;
  movStatoJson(d["movimento"].to<JsonObject>());
  String s;
  serializeJson(d, s);
  return s;
}

static esp_err_t hStato(httpd_req_t* r) {
  if (!auth(r)) return ESP_OK;
  return sendJson(r, statoJson());
}

static esp_err_t hConfig(httpd_req_t* r) {
  if (!auth(r)) return ESP_OK;
  char q[256];
  if (httpd_req_get_url_query_str(r, q, sizeof(q)) == ESP_OK) {
    String v;
    bool cam = false;
    if ((v = param(q, "intervallo")).length()) cfg.intervallo = constrain(v.toInt(), 0, 3600);
    if ((v = param(q, "giorni")).length()) cfg.giorni = constrain(v.toInt(), 0, 3650);
    if ((v = param(q, "risoluzione")).length()) { cfg.risoluzione = constrain(v.toInt(), FRAMESIZE_QVGA, FRAMESIZE_UXGA); cam = true; }
    if ((v = param(q, "qualita")).length()) { cfg.qualita = constrain(v.toInt(), 4, 63); cam = true; }
    if ((v = param(q, "capovolta")).length()) { cfg.capovolta = v.toInt() ? 1 : 0; cam = true; }
    if ((v = param(q, "specchiata")).length()) { cfg.specchiata = v.toInt() ? 1 : 0; cam = true; }
    // regolazioni: reg=<nome>&v=<valore> (vedi REG_NOMI in foto.cpp), reg=predefinite = tutte come le lascia il driver
    bool riavvia = false;
    if ((v = param(q, "reg")).length()) {
      int i, lo, hi;
      if (v == "predefinite") {
        cfg.regMask = 0;
        riavvia = cam = true;
      } else if (camRegNome(v.c_str(), i) && camRegLimiti(i, lo, hi) && param(q, "v").length()) {
        cfg.reg[i] = constrain(param(q, "v").toInt(), lo, hi);
        cfg.regMask |= 1UL << i;
        cam = true;
      } else {
        return sendError(r, "400 Bad Request", "regolazione sconosciuta");
      }
    }
    bool mov = false;
    if ((v = param(q, "mov")).length()) { mcfg.attivo = v.toInt() ? 1 : 0; mov = true; }
    if ((v = param(q, "sens")).length()) { mcfg.sensibilita = constrain(v.toInt(), 1, 10); mov = true; }
    if ((v = param(q, "durata")).length()) mcfg.durata = constrain(v.toInt(), 5, 300);
    if ((v = param(q, "fps")).length()) mcfg.fps = constrain(v.toInt(), 1, 2);
    if ((v = param(q, "zona")).length()) {
      uint64_t z = strtoull(v.c_str(), nullptr, 16) & MOV_ZONA_TUTTA;
      mcfg.zona = z ? z : MOV_ZONA_TUTTA;
      mov = true;
    }
    if (cam) camApplyConfig(riavvia);
    if (cam || mov) movReset();
    configSave();
  }
  return sendJson(r, statoJson());
}

// Cancellazione: /api/cancella?periodo=ora|oggi|settimana|tutto&foto=0|1&log=0|1 (come nei browser: ultima ora,
// da mezzanotte, ultimi 7 giorni, tutto). Si fa in sottofondo: l'avanzamento è in /api/stato → cancella.
static esp_err_t hCancella(httpd_req_t* r) {
  if (!auth(r)) return ESP_OK;
  if (!sdPronta()) return sendError(r, "409 Conflict", "microSD assente");
  String p = query(r, "periodo");
  bool foto = query(r, "foto") != "0", log = query(r, "log") != "0";
  if (!foto && !log) return sendError(r, "400 Bad Request", "niente da cancellare");
  time_t now = time(nullptr), da = 0;
  if (p != "tutto") {
    if (!oraValida()) return sendError(r, "409 Conflict", "ora non ancora sincronizzata");
    if (p == "ora") da = now - 3600;
    else if (p == "settimana") da = now - 7 * 86400;
    else if (p == "oggi") {
      struct tm t;
      localtime_r(&now, &t);
      t.tm_hour = t.tm_min = t.tm_sec = 0;
      t.tm_isdst = -1;
      da = mktime(&t);
    } else return sendError(r, "400 Bad Request", "periodo non valido");
  }
  if (!cancellaAvvia(da, foto, log)) return sendError(r, "409 Conflict", "cancellazione già in corso");
  Log.printf("Archivio: cancellazione richiesta (%s%s%s)\n", p.c_str(), foto ? ", foto" : "", log ? ", log" : "");
  return sendJson(r, statoJson());
}

static esp_err_t hGiorni(httpd_req_t* r) {
  if (!auth(r)) return ESP_OK;
  return sendJson(r, sdPronta() ? listaGiorni() : "[]");
}

static esp_err_t hOre(httpd_req_t* r) {
  if (!auth(r)) return ESP_OK;
  String g = query(r, "giorno");
  if (!nomeValido(g, 8)) return sendError(r, "400 Bad Request", "giorno non valido");
  return sendJson(r, listaOre(g));
}

static esp_err_t hListaFoto(httpd_req_t* r) {
  if (!auth(r)) return ESP_OK;
  String g = query(r, "giorno"), h = query(r, "ora");
  if (!nomeValido(g, 8) || !nomeValido(h, 2)) return sendError(r, "400 Bad Request", "giorno o ora non validi");
  return sendJson(r, listaFoto(g, h));
}

static esp_err_t hEventi(httpd_req_t* r) {
  if (!auth(r)) return ESP_OK;
  String g = query(r, "giorno");
  if (!nomeValido(g, 8)) return sendError(r, "400 Bad Request", "giorno non valido");
  return sendJson(r, sdPronta() ? listaEventi(g) : "[]");
}

static esp_err_t hEvento(httpd_req_t* r) {
  if (!auth(r)) return ESP_OK;
  String g = query(r, "giorno"), e = query(r, "ora");
  if (!nomeValido(g, 8) || !nomeValido(e, 6)) return sendError(r, "400 Bad Request", "giorno o ora non validi");
  return sendJson(r, listaEvento(g, e));
}

static esp_err_t hMovimento(httpd_req_t* r) {
  if (!auth(r)) return ESP_OK;
  JsonDocument d;
  movStatoJson(d.to<JsonObject>());
  String s;
  serializeJson(d, s);
  return sendJson(r, s);
}

// /sd/AAAAMMGG/HH/HHMMSS.jpg  oppure  /sd/AAAAMMGG/EV/HHMMSS/NNN.jpg (raffica)
static bool sdPathOk(const String& u) {
  if (!u.endsWith(".jpg") || u.length() < 22 || !nomeValido(u.substring(4, 12), 8) || u[12] != '/') return false;
  if (u.length() == 4 + 8 + 1 + 2 + 1 + 6 + 4)
    return nomeValido(u.substring(13, 15), 2) && u[15] == '/' && nomeValido(u.substring(16, 22), 6);
  if (u.length() == 4 + 8 + 1 + 2 + 1 + 6 + 1 + 3 + 4)
    return u.substring(13, 15) == "EV" && u[15] == '/' && nomeValido(u.substring(16, 22), 6) && u[22] == '/' &&
           nomeValido(u.substring(23, 26), 3);
  return false;
}

static esp_err_t hSd(httpd_req_t* r) {
  if (!auth(r)) return ESP_OK;
  String uri = r->uri;
  int qm = uri.indexOf('?');
  if (qm >= 0) uri = uri.substring(0, qm);
  if (!sdPathOk(uri)) return sendError(r, "400 Bad Request", "percorso non valido");
  File f = SD_MMC.open(uri.substring(3));
  if (!f) return sendError(r, "404 Not Found", "foto non trovata");
  common(r);
  httpd_resp_set_type(r, "image/jpeg");
  httpd_resp_set_hdr(r, "Cache-Control", "private, max-age=86400");  // una foto salvata non cambia più
  static uint8_t buf[4096];
  size_t n;
  esp_err_t e = ESP_OK;
  while (e == ESP_OK && (n = f.read(buf, sizeof(buf))) > 0) e = httpd_resp_send_chunk(r, (const char*)buf, n);
  f.close();
  if (e == ESP_OK) httpd_resp_send_chunk(r, nullptr, 0);
  return ESP_OK;
}

static esp_err_t hLog(httpd_req_t* r) {
  if (!auth(r)) return ESP_OK;
  String sd = query(r, "sd");
  if (sd.length()) {
    File f = SD_MMC.open(sd == "vecchio" ? LOG_SD_OLD : LOG_SD);
    if (!f) return sendError(r, "404 Not Found", "log non trovato sulla microSD");
    common(r);
    httpd_resp_set_type(r, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    static uint8_t buf[2048];
    size_t n;
    esp_err_t e = ESP_OK;
    while (e == ESP_OK && (n = f.read(buf, sizeof(buf))) > 0) e = httpd_resp_send_chunk(r, (const char*)buf, n);
    f.close();
    if (e == ESP_OK) httpd_resp_send_chunk(r, nullptr, 0);
    return ESP_OK;
  }
  common(r);
  httpd_resp_set_type(r, "text/plain; charset=utf-8");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  String t = logText();
  return httpd_resp_send(r, t.c_str(), t.length());
}

static esp_err_t hFlash(httpd_req_t* r) {
  if (!auth(r)) return ESP_OK;
  bool on = query(r, "on").toInt() != 0;
  flashSet(on);
  return sendJson(r, on ? "{\"flash\":true}" : "{\"flash\":false}");
}

static esp_err_t hTelecamere(httpd_req_t* r) { return auth(r) ? sendJson(r, gruppoElenco()) : ESP_OK; }

static esp_err_t hJs(httpd_req_t* r) {
  httpd_resp_set_type(r, "text/javascript; charset=utf-8");
  httpd_resp_set_hdr(r, "Cache-Control", "no-cache");
  return httpd_resp_sendstr(r, SICUREZZA_JS);
}
static esp_err_t hPaginaAccesso(httpd_req_t* r) { return pagina(r, PAGINA_ACCESSO); }

static esp_err_t hNumero(httpd_req_t* r) {
  JsonDocument d;
  d["n"] = sicNumero();
  d["s"] = RETE_NOME;   // serve al browser per ricavare la chiave
  String s;
  serializeJson(d, s);
  return sendJson(r, s);
}
static esp_err_t hAccesso(httpd_req_t* r) {
  if (troppi(r)) return ESP_OK;
  String c;
  if (!leggiCorpo(r, 96, c) || c.length() != 96) return sendError(r, "400 Bad Request", "dati non validi");
  if (!sicProva(c.substring(0, 32), "entra", c.substring(32))) return sbagliata(r);
  sicEsito(ipDiChi(r), true);
  return sendJson(r, "{\"k\":\"" + sicGettone() + "\"}");
}

// Saluto di un'altra telecamera: sigillato, e l'indirizzo scritto dentro deve essere quello da cui arriva
static esp_err_t hCiao(httpd_req_t* r) {
  String c, t;
  if (!leggiCorpo(r, 2048, c) || c.length() < 128) return sendError(r, "400 Bad Request", "dati non validi");
  std::string n(c.c_str(), 32);
  if (!sicNumeroUsa(n)) return sendError(r, "409 Conflict", "numero scaduto");
  JsonDocument m;
  uint32_t ip = ipDiChi(r);
  if (!sicApri(SIC_TELECAMERE, "ciao|" + n, c.c_str() + 32, t) || deserializeJson(m, t) ||
      IPAddress(ip).toString() != (m["ip"] | "")) {
    gruppoEstranea(ip);
    return sendError(r, "403 Forbidden", "altra password d'accesso");
  }
  // il nome predefinito (telecamera-xxxx) annuncioPulisci non lo lascia passare: lì basta controllare i caratteri
  String nome = m["nome"] | "";
  for (char x : nome) if (!isalnum((uint8_t)x) && x != '-') nome = "";
  if (!nome.length()) nome = CAM_HOSTNAME;
  gruppoCiao(ip, m["mac"] | "", nome.c_str(), (time_t)(m["ora"] | 0UL), m["vera"] | false, m["corr"] | false,
             m["fatti"] | 0UL, m["tot"] | 0UL);
  gruppoEsterna(m["es"] | "", m["ep"] | "", m["ev"] | 0UL);
  JsonDocument d;
  d["ora"] = oraVera() ? (uint32_t)time(nullptr) : 0;
  gruppoEsternaJson(d.as<JsonObject>(), true);   // la rete di casa scelta: chi chiama tiene la più nuova
  String s;
  serializeJson(d, s);
  return sendJson(r, sicSigilla(SIC_TELECAMERE, "risposta|" + n, s));
}

static esp_err_t esternaRisposta(httpd_req_t* r) {
  JsonDocument d;
  gruppoEsternaJson(d.to<JsonObject>(), false);
  d["rete"] = RETE_NOME;
  d["estranea"] = gruppoEstraneaVista();
  String s;
  serializeJson(d, s);
  return sendJson(r, s);
}
// Rete di casa: GET com'è (senza password); POST sigillata {s, p, v} la sceglie (s vuoto = nessuna). La pagina
// d'insieme la manda a ogni telecamera dell'elenco
static esp_err_t hEsterna(httpd_req_t* r) { return auth(r) ? esternaRisposta(r) : ESP_OK; }
static esp_err_t hEsternaScegli(httpd_req_t* r) {
  JsonDocument m;
  if (!sigillata(r, "esterna", m)) return ESP_OK;
  String s = m["s"] | "", p = m["p"] | "";
  if (s.length() > 32 || p.length() > 64 || (p.length() && p.length() < 8))
    return sendError(r, "400 Bad Request", "nome o password non validi");
  gruppoEsterna(s.c_str(), p.c_str(), m["v"] | 0UL);
  return esternaRisposta(r);
}

// Cambio delle password: POST sigillata con la chiave vecchia {p: password della rete ("" = la stessa), k: chiave
// nuova}. Vale dopo il riavvio, qualche secondo più tardi, così la pagina fa in tempo a dirlo a tutte
static esp_err_t hPassword(httpd_req_t* r) {
  JsonDocument m;
  if (!sigillata(r, "password", m)) return ESP_OK;
  String p = m["p"] | "";
  std::string k;
  if (!p.length()) p = RETE_PASS;
  if (const char* e = sicPassErrore(p)) return sendError(r, "400 Bad Request", e);
  if (!hexA(m["k"] | "", k) || k.size() != 32) return sendError(r, "400 Bad Request", "dati non validi");
  if (!sicSalva(RETE_NOME, p.c_str(), (const uint8_t*)k.data())) return sendError(r, "500 Internal Server Error", "memoria non scritta");
  Log.println("Password cambiate: riavvio");
  riavvioChiesto = (millis() + 8000) | 1;
  return sendJson(r, "{\"ok\":true}");
}

static esp_err_t hReti(httpd_req_t* r) { return auth(r) ? sendJson(r, gruppoReti()) : ESP_OK; }

static esp_err_t hOra(httpd_req_t* r) {
  if (!auth(r)) return ESP_OK;
  oraImposta((time_t)strtoul(query(r, "t").c_str(), nullptr, 10), "un telefono o PC");
  return sendJson(r, String("{\"ok\":") + (oraVera() ? "true" : "false") + "}");
}

static esp_err_t hNome(httpd_req_t* r) {
  if (!auth(r)) return ESP_OK;
  char q[256] = "";
  httpd_req_get_url_query_str(r, q, sizeof(q));
  String v = param(q, "v"), n = annuncioPulisci(v);
  if (v.length() && !n.length()) return sendError(r, "400 Bad Request", "nome non utilizzabile");
  if (n.length() && n != annuncioScelto && (uint32_t)MDNS.queryHost(n.c_str(), 1500))
    return sendError(r, "409 Conflict", "nome già usato da un altro dispositivo");
  nomeSalva(n.c_str());
  return sendJson(r, statoJson());
}

// Impostazioni di fabbrica: POST, così un indirizzo aperto per sbaglio non cancella niente
static esp_err_t hFabbrica(httpd_req_t* r) {
  if (!confermata(r, "fabbrica")) return ESP_OK;
  sendJson(r, "{\"ok\":true}");
  fabbricaChiedi();
  return ESP_OK;
}

// Etichetta da stampare: i dati (anche la password della rete di configurazione) li chiede a /api/stato, con la chiave
static esp_err_t hEtichetta(httpd_req_t* r) {
  return pagina(r, PAGINA_ETICHETTA);
}

// Aggiornamento del firmware: solo un .bin per ESP32 con la carta d'identità della camera
static esp_err_t hOta(httpd_req_t* r) {
  if (!confermata(r, "ota")) return ESP_OK;
  size_t total = r->content_len;
  if (!total) return sendError(r, "411 Length Required", "manca il file");
  static char buf[2048];
  static const char PAT[] = "TELECAMEREP1|" CAM_RUOLO "|";  // solo il firmware di questo progetto
  std::string window;
  bool marker = false, first = true;
  size_t got = 0;
  while (got < total) {
    int n = httpd_req_recv(r, buf, sizeof(buf));
    if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
    if (n <= 0) { Update.abort(); return sendError(r, "400 Bad Request", "trasferimento interrotto"); }
    if (first) {
      first = false;
      uint16_t chip = n >= 14 ? (uint8_t)buf[12] | ((uint8_t)buf[13] << 8) : 0xFFFF;
      if (n < 14 || (uint8_t)buf[0] != 0xE9 || chip != CONFIG_IDF_FIRMWARE_CHIP_ID)
        return sendError(r, "400 Bad Request", "non e' un firmware per questa scheda (ESP32)");
      if (!Update.begin(total)) return sendError(r, "413 Payload Too Large", Update.errorString());
    }
    if (!marker) {
      window.append(buf, n);
      marker = window.find(PAT) != std::string::npos;
      if (window.size() > 32) window.erase(0, window.size() - 32);
    }
    if (Update.write((uint8_t*)buf, n) != (size_t)n) { Update.abort(); return sendError(r, "500 Internal Server Error", Update.errorString()); }
    got += n;
  }
  if (!marker) { Update.abort(); return sendError(r, "400 Bad Request", "non e' il firmware di NoRouterCam"); }
  if (!Update.end(true)) return sendError(r, "500 Internal Server Error", Update.errorString());
  sendJson(r, "{\"ok\":true,\"msg\":\"Telecamera aggiornata: riavvio\"}");
  Log.println("Firmware aggiornato: riavvio");
  delay(1000);
  riavvia();  // vedi riavvio.h
  return ESP_OK;
}

// ============================================================
void httpReg(httpd_handle_t s, const char* uri, httpd_method_t m, esp_err_t (*h)(httpd_req_t*)) {
  httpd_uri_t u = {};
  u.uri = uri;
  u.method = m;
  u.handler = h;
  httpd_register_uri_handler(s, &u);
}

void httpBegin() {
  httpd_config_t c = HTTPD_DEFAULT_CONFIG();
  c.server_port = 80;
  c.ctrl_port = 32768;
  c.max_uri_handlers = 34;
  c.stack_size = 8192;
  c.lru_purge_enable = true;
  c.uri_match_fn = httpd_uri_match_wildcard;
  if (httpd_start(&web, &c) == ESP_OK) {
    httpReg(web, "/", HTTP_GET, hRoot);
    httpReg(web, "/cam", HTTP_GET, hCam);
    httpReg(web, "/api/telecamere", HTTP_GET, hTelecamere);
    httpReg(web, "/sicurezza.js", HTTP_GET, hJs);
    httpReg(web, "/accesso", HTTP_GET, hPaginaAccesso);
    httpReg(web, "/api/accesso", HTTP_GET, hNumero);
    httpReg(web, "/api/accesso", HTTP_POST, hAccesso);
    httpReg(web, "/api/password", HTTP_POST, hPassword);
    httpReg(web, "/api/esterna", HTTP_POST, hEsternaScegli);
    httpReg(web, "/api/ciao", HTTP_POST, hCiao);
    httpReg(web, "/api/ora", HTTP_GET, hOra);
    httpReg(web, "/api/esterna", HTTP_GET, hEsterna);
    httpReg(web, "/api/reti", HTTP_GET, hReti);
    httpReg(web, "/etichetta", HTTP_GET, hEtichetta);
    httpReg(web, "/api/nome", HTTP_GET, hNome);
    httpReg(web, "/foto.jpg", HTTP_GET, hFoto);
    httpReg(web, "/api/stato", HTTP_GET, hStato);
    httpReg(web, "/api/config", HTTP_GET, hConfig);
    httpReg(web, "/api/giorni", HTTP_GET, hGiorni);
    httpReg(web, "/api/cancella", HTTP_GET, hCancella);
    httpReg(web, "/api/ore", HTTP_GET, hOre);
    httpReg(web, "/api/foto", HTTP_GET, hListaFoto);
    httpReg(web, "/api/flash", HTTP_GET, hFlash);
    httpReg(web, "/api/eventi", HTTP_GET, hEventi);
    httpReg(web, "/api/evento", HTTP_GET, hEvento);
    httpReg(web, "/api/movimento", HTTP_GET, hMovimento);
    httpReg(web, "/api/log", HTTP_GET, hLog);
    httpReg(web, "/api/ota", HTTP_POST, hOta);
    httpReg(web, "/api/fabbrica", HTTP_POST, hFabbrica);
    httpReg(web, "/sd/*", HTTP_GET, hSd);
    httpReg(web, "/*", HTTP_GET, hAltro);  // portale: qualsiasi indirizzo porta alla pagina d'insieme
  }
  httpd_config_t s = HTTPD_DEFAULT_CONFIG();
  s.server_port = 81;
  s.ctrl_port = 32769;
  s.stack_size = 4096;
  s.lru_purge_enable = true;
  if (httpd_start(&streamSrv, &s) == ESP_OK) httpReg(streamSrv, "/stream", HTTP_GET, hStream);
}
