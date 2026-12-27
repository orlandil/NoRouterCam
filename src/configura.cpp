// NoRouterCam — prima accensione (o dopo le impostazioni di fabbrica): finché non si scelgono le password la telecamera
// non fotografa e non fa vedere niente. Crea la rete CONF_RETE-XXXX, con una pagina sola (si apre da sé):
//   - "è la prima": nome della rete, password della rete, password d'accesso;
//   - "aggiungila alle altre": gli stessi dati; li prova subito con il capo e dice che cosa è sbagliato.
// Indirizzo 192.168.5.1 (e non .4.1) perché per la prova si entra intanto nella rete del capo, sullo stesso canale.
#include "camera.h"
#include <WiFi.h>
#include <DNSServer.h>
#include <esp_http_server.h>
#include <esp_mac.h>
#include "configura.h"
#include "riavvio.h"

#define CONF_IP "192.168.5.1"

static httpd_handle_t srv = nullptr;
static DNSServer dns;
static SemaphoreHandle_t mtx;
static String s, p, a, msg;                 // con mtx
static bool nuovo, forza;
static volatile bool chiesta = false;
static const char* volatile fase = "attesa";   // attesa, prova, errore, nontrovata, fatto
static uint32_t riavvioAlle = 0;

static esp_err_t hPagina(httpd_req_t* r) {
  httpd_resp_set_type(r, "text/html; charset=utf-8");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  return httpd_resp_sendstr(r, PAGINA_CONFIGURA);
}
static esp_err_t hAltro(httpd_req_t* r) {   // portale: qualsiasi indirizzo porta alla pagina
  httpd_resp_set_status(r, "302 Found");
  httpd_resp_set_hdr(r, "Location", "http://" CONF_IP "/");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  return httpd_resp_send(r, nullptr, 0);
}
static esp_err_t risposta(httpd_req_t* r) {
  JsonDocument d;
  xSemaphoreTake(mtx, portMAX_DELAY);
  d["fase"] = (const char*)fase;
  d["msg"] = msg;
  xSemaphoreGive(mtx);
  String t;
  serializeJson(d, t);
  httpd_resp_set_type(r, "application/json");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  return httpd_resp_sendstr(r, t.c_str());
}
static esp_err_t hStato(httpd_req_t* r) { return risposta(r); }
static esp_err_t hDati(httpd_req_t* r) {
  JsonDocument d;
  String c;
  if (!leggiCorpo(r, 1024, c) || deserializeJson(d, c)) {
    httpd_resp_set_status(r, "400 Bad Request");
    return httpd_resp_sendstr(r, "dati non validi");
  }
  xSemaphoreTake(mtx, portMAX_DELAY);
  if (!chiesta && !riavvioAlle) {
    s = d["s"] | "";
    p = d["p"] | "";
    a = d["a"] | "";
    nuovo = d["nuovo"] | false;
    forza = d["forza"] | false;
    const char* e = sicReteErrore(s);
    if (!e) e = sicPassErrore(p);
    if (!e && a.length() < SIC_PASS_MIN) e = "password d'accesso: almeno 10 caratteri";
    if (!e && a == p) e = "le due password devono essere diverse";
    msg = e ? e : "";
    fase = e ? "errore" : "prova";
    chiesta = !e;
  }
  xSemaphoreGive(mtx);
  return risposta(r);
}

void configuraBegin() {
  mtx = xSemaphoreCreateMutex();
  uint8_t m[6];
  esp_read_mac(m, ESP_MAC_WIFI_STA);
  char nome[40];
  snprintf(nome, sizeof(nome), CONF_RETE "-%02X%02X", m[4], m[5]);
  WiFi.persistent(false);
  WiFi.mode(WIFI_AP_STA);
  WiFi.setSleep(false);
  IPAddress ip;
  ip.fromString(CONF_IP);
  WiFi.softAPConfig(ip, ip, IPAddress(255, 255, 255, 0));
  WiFi.softAP(nome, CONF_PASS, RETE_CANALE, 0, 2);
  dns.setErrorReplyCode(DNSReplyCode::NoError);
  dns.start(53, "*", ip);
  httpd_config_t c = HTTPD_DEFAULT_CONFIG();
  c.stack_size = 8192;
  c.lru_purge_enable = true;
  c.uri_match_fn = httpd_uri_match_wildcard;
  if (httpd_start(&srv, &c) == ESP_OK) {
    httpReg(srv, "/", HTTP_GET, hPagina);
    httpReg(srv, "/api/configura", HTTP_GET, hStato);
    httpReg(srv, "/api/configura", HTTP_POST, hDati);
    httpReg(srv, "/*", HTTP_GET, hAltro);
  }
  Log.printf("Da configurare: rete \"%s\", password \"%s\", http://" CONF_IP "\n", nome, CONF_PASS);
}

static void esito(const char* f, const char* m) {
  xSemaphoreTake(mtx, portMAX_DELAY);
  fase = f;
  msg = m;
  chiesta = false;
  xSemaphoreGive(mtx);
  Log.printf("Configurazione: %s %s\n", f, m);
}

// Entra un attimo nella rete del gruppo e saluta il capo: così si sa subito se una password è sbagliata
static bool provaGruppo(const uint8_t* k) {
  WiFi.begin(s.c_str(), p.c_str(), RETE_CANALE);
  for (int i = 0; i < 60 && WiFi.status() != WL_CONNECTED; i++) {
    dns.processNextRequest();
    delay(200);
  }
  bool ok = false;
  if (WiFi.status() != WL_CONNECTED) {
    esito("errore", "la password della rete non è giusta");
  } else {
    sicUsa(k);
    JsonDocument in, out;
    in["mac"] = WiFi.macAddress();
    in["nome"] = "telecamera";
    in["ip"] = WiFi.localIP().toString();
    int c = 0;
    for (int i = 0; i < 3 && c <= 0; i++) c = telecameraChiama(CAPO_IP, in, out);
    ok = c == 200;
    if (c == 403) esito("errore", "la password d'accesso non è giusta");
    else if (!ok) esito("errore", "la telecamera principale non risponde: riprova");
  }
  WiFi.disconnect();
  return ok;
}

void configuraPoll() {
  dns.processNextRequest();
  if (riavvioAlle && (int32_t)(millis() - riavvioAlle) >= 0) riavvia();
  if (!chiesta) return;
  // da qui a esito() hDati non tocca più s, p, a
  int n = WiFi.scanNetworks(false, false, false, 300, RETE_CANALE, s.c_str());
  bool vista = false;
  for (int i = 0; i < n; i++) vista |= WiFi.SSID(i) == s;
  WiFi.scanDelete();
  if (nuovo && vista) return esito("errore", "una rete con questo nome c'è già: cambia nome, o scegli di aggiungerla alle altre");
  if (!nuovo && !vista && !forza) return esito("nontrovata", "");
  uint8_t k[32];
  sicChiave(s, a, k);
  if (!nuovo && vista && !provaGruppo(k)) return;
  if (!sicSalva(s.c_str(), p.c_str(), k)) return esito("errore", "memoria non scritta: riprova");
  riavvioAlle = millis() + 6000;   // la pagina fa in tempo a leggere che è andata bene
  esito("fatto", "");
}
