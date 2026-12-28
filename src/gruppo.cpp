// NoRouterCam — la rete delle telecamere, senza router né centrale (vedi camera.h).
//
// Tutte usano la stessa rete RETE_NOME / RETE_PASS sul canale RETE_CANALE:
//   - all'accensione una telecamera la cerca; se c'è ci entra ("ospite");
//   - se non la trova per qualche giro (da 2 a 5, secondo l'ultima cifra del MAC: così due accese insieme di
//     solito non la creano tutte e due) la crea lei e diventa il "capo", sempre 192.168.4.1;
//   - se per caso ci sono due capi (accese nello stesso istante, o un capo tornato dopo un guasto), quello con il
//     MAC della rete più alto se ne accorge al controllo e diventa ospite dell'altro;
//   - se il capo si spegne, gli ospiti perdono la rete, la cercano, non la trovano e uno di loro la ricrea.
// Gli ospiti si fanno sentire dal capo ogni CIAO_MS (/api/ciao): il capo tiene così l'elenco per la pagina
// d'insieme, e nella risposta dà l'ora (che il capo ha da un telefono o da un'altra telecamera).
// Il capo fa anche da portale: risponde a tutti i nomi (DNS) con 192.168.4.1, così il telefono che entra nella rete
// apre da solo la pagina d'insieme (http.cpp).
//
// Rete WiFi di casa (facoltativa, si sceglie dalla pagina d'insieme): se c'è, le telecamere entrano in quella e non
// creano la loro. L'ora arriva da internet (NTP); la pagina d'insieme la dà ognuna (http://noroutercam.local: il nome
// lo prende quella con il MAC più basso); le compagne si trovano con mDNS (servizio _cam-gruppo._tcp). Se la rete di
// casa non c'è o si perde, tornano alla loro e riprovano ogni EXT_RIPROVA_MS. La scelta (con un numero di versione:
// vince la più nuova) passa da una telecamera all'altra con /api/ciao; quelle sulla rete di casa guardano ogni tanto
// se c'è una rete delle telecamere (una rimasta spenta durante il cambio), ci entrano un attimo e gliela passano.
// Ospiti e telecamere sulla rete di casa controllano con un ping che il capo o il router le sentano davvero: una
// ESP32 staccata senza accorgersene resterebbe "collegata" e irraggiungibile (wifi_vivo.h).
#include "camera.h"
#include <WiFi.h>
#include <DNSServer.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <esp_mac.h>
#include <mdns.h>
#include "annuncio.h"
#include "wifi_vivo.h"

#define CIAO_MS        10000   // l'ospite si fa sentire dal capo
#define SPARITA_MS     35000   // il capo toglie dall'elenco chi non sente da così
#define PERSA_MS       15000   // ospite senza rete da così: torna a cercare il capo
#define PRIMO_CONTR_MS 15000   // il capo, appena nato, guarda presto se c'è un altro capo...
#define CONTROLLO_MS   30000   // ...e poi ogni 30 s (solo sul proprio canale: i telefoni non se ne accorgono)
#define MAX_TEL        12      // il capo regge al massimo 10 collegamenti (telefoni compresi)
#define EXT_RIPROVA_MS 120000  // rete di casa: ogni quanto si riprova (e si guarda se c'è una rete delle telecamere)
#define EXT_PERSA_MS   30000   // senza la rete di casa da così: si torna alla propria
#define EXT_CERCA_MS   15000   // sulla rete di casa: ogni quanto si cercano le compagne (mDNS)
#define EXT_SPARITA_MS 50000
#define NOME_COMUNE    "noroutercam"   // http://noroutercam.local sulla rete di casa

enum Stato : uint8_t { CERCA, OSPITE, CAPO, ESTERNA };
static volatile Stato stato = CERCA;
static DNSServer dns;
static SemaphoreHandle_t mtx, radio;   // radio: una ricerca delle reti alla volta
static uint8_t apMac[6];      // MAC della rete che questa telecamera crea quando fa da capo
static String mioMac;

#define CIAO_SVELTO_MS 2000    // mentre l'ora non è vera o le foto si correggono: le conferme arrivano subito
// fidata = ha dimostrato di avere la password d'accesso: solo queste vanno nella pagina, che a loro dà il gettone
struct Tel { char mac[18]; uint32_t ip; char nome[32]; uint32_t visto; bool fidata, vera, corr; uint32_t fatti, tot; };
static Tel tel[MAX_TEL];
static int nTel = 0;

// Rete di casa scelta (NVS "grp"): nome vuoto = nessuna. Versione: l'ora della scelta, vince la più nuova
static Preferences gp;
static char extS[33] = "", extP[65] = "";
static uint32_t extV = 0;
static volatile uint32_t extProssimo = 0;   // millis() del prossimo tentativo
static volatile bool extCambiata = false;
static char extErr[64] = "";
static volatile uint8_t ultimoMotivo = 0;   // perché si è staccata l'ultima volta (WIFI_REASON_...)

// Battito: un respiro del flash (come il LED dell'ESP rete), all'intensità dei lampi del tasto RST, a ogni
// autocontrollo (capo: c'è un altro capo?; ospiti e rete di casa: il ping del capo o del router, wifi_vivo.h).
// Niente battito = la telecamera non sta controllando (sta cercando la rete o è ferma). Non se il flash è acceso a
// mano (lo spegnerebbe)
static void battito() { flashRespiro(); }

bool gruppoCapo() { return stato == CAPO; }
bool gruppoEsternaAttiva() { return stato == ESTERNA; }
bool gruppoCollegata() { return stato == CAPO || ((stato == OSPITE || stato == ESTERNA) && WiFi.status() == WL_CONNECTED); }
int gruppoRssi() { return stato != CAPO && WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0; }

static String codifica(const char* s) {
  static const char H[] = "0123456789ABCDEF";
  String r;
  for (; *s; s++) {
    uint8_t c = *s;
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') r += (char)c;
    else { r += '%'; r += H[c >> 4]; r += H[c & 15]; }
  }
  return r;
}

// Rete di casa arrivata (dalla pagina, dal capo o da una compagna): si tiene se è più nuova. true = cambiata
bool gruppoEsterna(const char* s, const char* p, uint32_t v) {
  if (!v || strlen(s) > 32 || strlen(p) > 64) return false;
  xSemaphoreTake(mtx, portMAX_DELAY);
  bool nuova = v > extV;
  if (nuova) {
    strlcpy(extS, s, sizeof(extS));
    strlcpy(extP, p, sizeof(extP));
    extV = v;
    extErr[0] = 0;
    gp.putString("s", extS);
    gp.putString("p", extP);
    gp.putUInt("v", extV);
  }
  xSemaphoreGive(mtx);
  if (!nuova) return false;
  if (s[0]) Log.printf("Rete di casa scelta: \"%s\"\n", s);
  else Log.println("Rete di casa tolta: si usa la rete delle telecamere");
  extProssimo = millis() + 3000;   // un attimo: la pagina intanto la manda anche alle altre
  extCambiata = true;
  return true;
}

// Per /api/esterna e /api/ciao. pass = anche la password (solo tra telecamere, o a chi la imposta)
void gruppoEsternaJson(JsonObject o, bool pass) {
  xSemaphoreTake(mtx, portMAX_DELAY);
  o["es"] = (const char*)extS;
  if (pass) o["ep"] = (const char*)extP;
  o["ev"] = extV;
  if (!pass) o["errore"] = (const char*)extErr;
  xSemaphoreGive(mtx);
  if (!pass) o["attiva"] = stato == ESTERNA;
}

// Reti WiFi intorno, per la scelta nella pagina: JSON [{s, r (dBm), c (con password)}], dalla più forte
String gruppoReti() {
  xSemaphoreTake(radio, portMAX_DELAY);
  int n = WiFi.scanNetworks(false, false, false, 150);
  JsonDocument d;
  JsonArray a = d.to<JsonArray>();
  for (int k = 0; k < n && a.size() < 20; k++) {
    String s = WiFi.SSID(k);
    if (!s.length() || s == RETE_NOME) continue;
    bool dup = false;
    for (JsonObject o : a) if (s == (const char*)o["s"]) { dup = true; break; }
    if (dup) continue;   // in ordine di segnale: il primo è il più forte
    JsonObject o = a.add<JsonObject>();
    o["s"] = s;
    o["r"] = WiFi.RSSI(k);
    o["c"] = WiFi.encryptionType(k) != WIFI_AUTH_OPEN;
  }
  WiFi.scanDelete();
  xSemaphoreGive(radio);
  String r;
  serializeJson(d, r);
  return r;
}

// C'è un capo? Tra quelli trovati quello con il MAC più basso (è quello che resta, se sono due). false = nessuno
static bool trovaCapo(uint8_t* bssid) {
  xSemaphoreTake(radio, portMAX_DELAY);
  int n = WiFi.scanNetworks(false, false, false, 300, RETE_CANALE, RETE_NOME);
  bool ok = false;
  for (int k = 0; k < n; k++) {
    if (WiFi.SSID(k) != RETE_NOME) continue;
    const uint8_t* b = WiFi.BSSID(k);
    if (!b || !memcmp(b, apMac, 6)) continue;   // non è la propria
    if (!ok || memcmp(b, bssid, 6) < 0) memcpy(bssid, b, 6);
    ok = true;
  }
  WiFi.scanDelete();
  xSemaphoreGive(radio);
  return ok;
}

// La rete di casa scelta c'è? (su tutti i canali: non si sa quale usa il router)
static bool trovaEsterna() {
  char s[33];
  xSemaphoreTake(mtx, portMAX_DELAY);
  strlcpy(s, extS, sizeof(s));
  xSemaphoreGive(mtx);
  if (!s[0]) return false;
  xSemaphoreTake(radio, portMAX_DELAY);
  int n = WiFi.scanNetworks(false, false, false, 120, 0, s);
  bool ok = false;
  for (int k = 0; k < n; k++) if (WiFi.SSID(k) == s) ok = true;
  WiFi.scanDelete();
  xSemaphoreGive(radio);
  if (!ok) snprintf(extErr, sizeof(extErr), "rete non trovata");
  return ok;
}

// Il controllo di wifi_vivo.h ricorda se chi fa la rete ha mai risposto al ping. Il capo risponde sempre, un router di
// casa può non farlo mai: la memoria è separata, altrimenti passando dal capo a quel router il WiFi si rifarebbe senza
// fine. Quella della rete di casa riparte da capo quando se ne sceglie un'altra (v = versione della scelta)
static void vivoRete(bool casa, uint32_t v = 0) {
  static bool risponde[2] = {false, false};
  static int8_t rete = -1;
  static uint32_t vCasa = 0;
  if (rete >= 0) risponde[rete] = wifiVivo.risponde;
  if (casa && v != vCasa) {
    vCasa = v;
    risponde[1] = false;
  }
  rete = casa;
  wifiVivo.risponde = risponde[rete];
}

static void entra(const uint8_t* bssid) {
  Log.printf("Rete \"%s\" trovata (capo %02X:%02X:%02X:%02X:%02X:%02X): entro\n", RETE_NOME, bssid[0], bssid[1],
             bssid[2], bssid[3], bssid[4], bssid[5]);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);   // diretta fluida
  vivoRete(false);
  WiFi.begin(RETE_NOME, RETE_PASS, RETE_CANALE, bssid);
  stato = OSPITE;
}

static void diventaCapo() {
  WiFi.disconnect(true);
  WiFi.mode(WIFI_AP_STA);   // STA serve solo per controllare che non ci sia un altro capo
  WiFi.setSleep(false);
  IPAddress ip;
  ip.fromString(CAPO_IP);
  WiFi.softAPConfig(ip, ip, IPAddress(255, 255, 255, 0));
  if (!WiFi.softAP(RETE_NOME, RETE_PASS, RETE_CANALE, 0, 10)) {
    Log.println("Non riesco a creare la rete: riprovo");
    WiFi.mode(WIFI_STA);
    return;
  }
  dns.setErrorReplyCode(DNSReplyCode::NoError);
  dns.start(53, "*", ip);   // portale: qualsiasi nome porta qui
  xSemaphoreTake(mtx, portMAX_DELAY);
  nTel = 0;
  xSemaphoreGive(mtx);
  stato = CAPO;
  Log.printf("Nessuna rete \"%s\": la creo io (capo, http://%s)\n", RETE_NOME, CAPO_IP);
  flashLampo(40);
}

static void lasciaCapo() {
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  stato = CERCA;
}

static void entraEsterna() {
  if (stato == CAPO) lasciaCapo();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  char s[33], p[65];
  xSemaphoreTake(mtx, portMAX_DELAY);
  strlcpy(s, extS, sizeof(s));
  strlcpy(p, extP, sizeof(p));
  uint32_t v = extV;
  nTel = 0;
  xSemaphoreGive(mtx);
  Log.printf("Rete di casa \"%s\" trovata: entro\n", s);
  ultimoMotivo = 0;
  vivoRete(true, v);
  WiFi.begin(s, p);
  stato = ESTERNA;
}

// Numero usa e getta dall'altra telecamera, messaggio sigillato con quello, risposta sigillata con lo stesso: chi non
// ha la password d'accesso non legge (c'è la password della rete di casa), non si spaccia per una telecamera e non può
// ripetere un messaggio registrato
int telecameraChiama(const String& host, JsonDocument& in, JsonDocument& out) {
  HTTPClient h;
  h.setTimeout(2500);
  h.setConnectTimeout(2500);
  if (!h.begin("http://" + host + "/api/accesso")) return 0;
  int c = h.GET();
  JsonDocument d;
  bool ok = c == 200 && h.getSize() < 300 && !deserializeJson(d, h.getString());
  h.end();
  if (!ok) return c > 0 && c != 403 ? c : 0;
  String n = d["n"] | "", testo;
  if (n.length() != 32) return 0;
  serializeJson(in, testo);
  if (!h.begin("http://" + host + "/api/ciao")) return 0;
  c = h.POST(n + sicSigilla(SIC_TELECAMERE, std::string("ciao|") + n.c_str(), testo));
  if (c == 200) {
    String r = h.getSize() < 4096 ? h.getString() : String();
    if (!sicApri(SIC_TELECAMERE, std::string("risposta|") + n.c_str(), r.c_str(), testo) || deserializeJson(out, testo)) c = 403;
  }
  h.end();
  return c;
}

static volatile uint32_t estranea = 0;
void gruppoEstranea(uint32_t ip) {
  if (!gruppoEstraneaVista()) Log.printf("Una telecamera con un'altra password d'accesso: %s\n", IPAddress(ip).toString().c_str());
  estranea = millis() | 1;
}
bool gruppoEstraneaVista() { return estranea && millis() - estranea < 120000; }

// "Ci sono" a un'altra telecamera (il capo, o una compagna sulla rete di casa), con il nome, l'ora (se vera) e la
// rete di casa scelta; risponde con la sua ora e la sua scelta (si tiene la più nuova)
// Risposta di telecameraChiama
static int ciao(const String& host) {
  JsonDocument in, out;
  uint32_t fatti, tot;
  correzioneAvanzamento(fatti, tot);
  in["mac"] = mioMac;
  in["nome"] = nomeVisibile();
  in["ip"] = WiFi.localIP().toString();
  in["ora"] = oraVera() ? (uint32_t)time(nullptr) : 0;   // solo l'ora vera
  in["vera"] = oraVera();
  in["corr"] = correzioneInCorso();
  in["fatti"] = fatti;
  in["tot"] = tot;
  gruppoEsternaJson(in.as<JsonObject>(), true);
  int c = telecameraChiama(host, in, out);
  if (c == 200) {
    oraImposta(out["ora"] | 0, stato == ESTERNA ? "un'altra telecamera" : "il capo");
    gruppoEsterna(out["es"] | "", out["ep"] | "", out["ev"] | 0);
  } else if (c == 403) {
    Log.printf("%s ha un'altra password d'accesso\n", host.c_str());
  }
  return c;
}

// Posto nell'elenco per questo MAC: quello che c'è, uno nuovo o quello sentito meno di recente (con mtx preso)
static Tel& posto(const char* mac, bool& nuovo) {
  int k = 0;
  while (k < nTel && strcmp(tel[k].mac, mac)) k++;
  nuovo = k == nTel;
  if (nuovo) {
    if (nTel < MAX_TEL) {
      nTel++;
    } else {
      k = 0;
      for (int j = 1; j < nTel; j++) if ((int32_t)(tel[j].visto - tel[k].visto) < 0) k = j;
    }
    tel[k] = {};
    strlcpy(tel[k].mac, mac, sizeof(tel[k].mac));
  }
  return tel[k];
}

static String annuncioPulito(const String& n) {
  return n.startsWith(CAM_HOSTNAME "-") && n.length() == strlen(CAM_HOSTNAME) + 5 ? CAM_HOSTNAME "-" + annuncioPulisci(n.substring(strlen(CAM_HOSTNAME) + 1)) : annuncioPulisci(n);
}

// ---- rete di casa: le compagne con mDNS, il nome comune, la scelta da passare ----
static void txtMetti(const char* k, const String& v) { MDNS.addServiceTxt("cam-gruppo", "tcp", k, v); }

static void txtAggiorna() {
  static String fatto;
  String n = nomeVisibile();
  String v = n + (oraVera() ? "1" : "0") + (correzioneInCorso() ? "1" : "0");
  if (v == fatto) return;
  fatto = v;
  txtMetti("n", n);
  txtMetti("v", oraVera() ? "1" : "0");
  txtMetti("c", correzioneInCorso() ? "1" : "0");
}

static int giriCerca = 0;
static uint32_t prossimaCompagna = 0;

static void cercaCompagne() {
  int n = MDNS.queryService("cam-gruppo", "tcp");   // aspetta qualche secondo le risposte
  String sentire[3];
  xSemaphoreTake(mtx, portMAX_DELAY);
  for (int i = 0; i < n; i++) {
    String mac = MDNS.txt(i, "m");
    uint32_t ip = (uint32_t)MDNS.address(i);
    if (mac.length() != 17 || mac == mioMac || !ip) continue;
    bool nuovo;
    Tel& t = posto(mac.c_str(), nuovo);
    if (nuovo) Log.printf("Compagna sulla rete di casa: %s (%s)\n", MDNS.txt(i, "n").c_str(), IPAddress(ip).toString().c_str());
    if (t.ip != ip) t.fidata = false;   // mDNS lo può scrivere chiunque: si aspetta il saluto
    t.ip = ip;
    strlcpy(t.nome, annuncioPulito(MDNS.txt(i, "n")).c_str(), sizeof(t.nome));
    if (!t.nome[0]) strlcpy(t.nome, "telecamera", sizeof(t.nome));
    t.vera = MDNS.txt(i, "v") == "1";
    t.corr = MDNS.txt(i, "c") == "1";
    t.fatti = t.tot = 0;
    t.visto = millis();
  }
  // a giro se ne salutano fino a tre: si passano l'ora (a chi non ce l'ha) e la rete di casa scelta più nuova
  int vive = 0;
  for (int k = 0; k < nTel; k++) if (millis() - tel[k].visto < EXT_SPARITA_MS) vive++;
  for (int j = 0; j < 3 && j < vive; j++) {
    int scelta = prossimaCompagna++ % vive;
    for (int k = 0; k < nTel; k++)
      if (millis() - tel[k].visto < EXT_SPARITA_MS && !scelta--) { sentire[j] = IPAddress(tel[k].ip).toString(); break; }
  }
  xSemaphoreGive(mtx);
  for (const String& h : sentire) {
    if (!h.length()) continue;
    int c = ciao(h);
    if (c != 200 && c != 403) continue;   // non risponde: resta com'era
    IPAddress ip;
    ip.fromString(h);
    xSemaphoreTake(mtx, portMAX_DELAY);
    for (int k = 0; k < nTel; k++) if (tel[k].ip == (uint32_t)ip) tel[k].fidata = c == 200;
    xSemaphoreGive(mtx);
  }
  giriCerca++;
}

// http://noroutercam.local: lo prende quella con il MAC più basso tra quelle che si vedono (dopo due giri di ricerca)
static bool nomeMio = false;
static void nomeComune(bool via) {
  bool mio = false;
  if (!via && giriCerca >= 2) {
    mio = true;
    xSemaphoreTake(mtx, portMAX_DELAY);
    for (int k = 0; k < nTel; k++)
      if (tel[k].fidata && millis() - tel[k].visto < EXT_SPARITA_MS && strcmp(tel[k].mac, mioMac.c_str()) < 0) mio = false;
    xSemaphoreGive(mtx);
  }
  mdns_ip_addr_t a = {};
  a.addr.type = ESP_IPADDR_TYPE_V4;
  a.addr.u_addr.ip4.addr = (uint32_t)WiFi.localIP();
  if (mio && !nomeMio) {
    if (mdns_delegate_hostname_add(NOME_COMUNE, &a) == ESP_OK) {
      nomeMio = true;
      Log.println("Pagina d'insieme anche su http://" NOME_COMUNE ".local");
    }
  } else if (mio) {
    mdns_delegate_hostname_set_address(NOME_COMUNE, &a);
  } else if (nomeMio) {
    mdns_delegate_hostname_remove(NOME_COMUNE);
    nomeMio = false;
  }
}

// Una rete delle telecamere mentre si è sulla rete di casa: una telecamera rimasta indietro. Ci si entra un attimo e le
// si passa la scelta (lei risponde con la sua, se è più nuova: per esempio "torna alla rete delle telecamere")
static uint8_t spintoA[6];
static uint32_t spintoV = 0;
static void spingi(const uint8_t* b) {
  char s[33], p[65];
  uint32_t v;
  xSemaphoreTake(mtx, portMAX_DELAY);
  strlcpy(s, extS, sizeof(s));
  strlcpy(p, extP, sizeof(p));
  v = extV;
  xSemaphoreGive(mtx);
  if (v == spintoV && !memcmp(b, spintoA, 6)) return;   // già fatto
  Log.printf("C'è una rete \"%s\" (una telecamera rimasta indietro): le passo la rete di casa\n", RETE_NOME);
  WiFi.disconnect();
  vTaskDelay(pdMS_TO_TICKS(200));
  WiFi.begin(RETE_NOME, RETE_PASS, RETE_CANALE, b);
  for (int k = 0; k < 40 && WiFi.status() != WL_CONNECTED; k++) vTaskDelay(pdMS_TO_TICKS(200));
  if (WiFi.status() == WL_CONNECTED) {
    ciao(CAPO_IP);
    memcpy(spintoA, b, 6);
    spintoV = v;
  }
  WiFi.disconnect();
  vTaskDelay(pdMS_TO_TICKS(200));
  if (extCambiata) return;   // la sua era più nuova: ci pensa il giro
  ultimoMotivo = 0;
  WiFi.begin(s, p);
}

static void task(void*) {
  const int giriMax = 2 + apMac[5] % 4;
  int giri = 0;
  uint32_t persaDa = millis(), ultimoCiao = 0, prossimoControllo = 0, prossimaRicerca = 0, prossimoGiro = 0;
  bool eraCollegata = false, collegataQui = false;
  extProssimo = millis() + EXT_RIPROVA_MS + (apMac[5] % 8) * 4000;   // dalla propria rete non riprovano tutte insieme
  bool subito = true;   // all'accensione la rete di casa si cerca per prima
  for (;;) {
    // rete di casa scelta: dalla propria si riprova ogni tanto
    xSemaphoreTake(mtx, portMAX_DELAY);
    bool ext = extS[0] != 0;
    xSemaphoreGive(mtx);
    if (stato != ESTERNA && ext && (subito || (int32_t)(millis() - extProssimo) >= 0)) {
      extProssimo = millis() + EXT_RIPROVA_MS + (apMac[5] % 8) * 4000;
      extCambiata = false;
      subito = false;
      if (trovaEsterna()) {
        entraEsterna();
        persaDa = millis();
        eraCollegata = collegataQui = false;
        continue;
      }
    }
    subito = false;
    // collegata solo per la scheda: il capo o il router non la sentono più (wifi_vivo.h)
    if (wifiVivoPoll((stato == OSPITE || stato == ESTERNA) && WiFi.status() == WL_CONNECTED)) {
      Log.printf("WiFi: %s non risponde piu', lo rifaccio\n", stato == OSPITE ? "il capo" : "il router");
      if (stato == OSPITE) {
        WiFi.disconnect(true);
        stato = CERCA;
      } else {
        char s[33], p[65];
        xSemaphoreTake(mtx, portMAX_DELAY);
        strlcpy(s, extS, sizeof(s));
        strlcpy(p, extP, sizeof(p));
        xSemaphoreGive(mtx);
        WiFi.disconnect();
        vTaskDelay(pdMS_TO_TICKS(100));
        ultimoMotivo = 0;
        WiFi.begin(s, p);
      }
      continue;
    }
    switch (stato) {
      case CERCA: {
        uint8_t b[6];
        if (trovaCapo(b)) {
          entra(b);
          giri = 0;
          persaDa = millis();
          eraCollegata = false;
        } else if (++giri >= giriMax) {
          giri = 0;
          diventaCapo();
          prossimoControllo = millis() + PRIMO_CONTR_MS;
        } else {
          vTaskDelay(pdMS_TO_TICKS(700));
        }
        break;
      }
      case OSPITE: {
        bool c = WiFi.status() == WL_CONNECTED;
        if (c) {
          persaDa = millis();
          if (!eraCollegata) {
            Log.printf("Dentro la rete \"%s\": http://%s/cam (segnale %d dBm)\n", RETE_NOME,
                       WiFi.localIP().toString().c_str(), WiFi.RSSI());
            flashLampo(40);
            ultimoCiao = millis() - CIAO_MS;   // subito
          }
          if (millis() - ultimoCiao >= (oraVera() && !correzioneInCorso() ? CIAO_MS : CIAO_SVELTO_MS)) {
            ultimoCiao = millis();
            ciao(CAPO_IP);
          }
        } else if (millis() - persaDa > PERSA_MS) {
          Log.println("Rete persa: cerco il capo");
          WiFi.disconnect(true);
          stato = CERCA;
        }
        eraCollegata = c;
        vTaskDelay(pdMS_TO_TICKS(200));
        break;
      }
      case CAPO: {
        dns.processNextRequest();
        if ((int32_t)(millis() - prossimoControllo) >= 0) {
          prossimoControllo = millis() + CONTROLLO_MS;
          uint8_t b[6];
          bool altro = trovaCapo(b);
          battito();
          if (altro && memcmp(b, apMac, 6) < 0) {
            Log.println("C'è un altro capo: divento ospite");
            lasciaCapo();
          }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
        break;
      }
      case ESTERNA: {
        if (extCambiata) {   // scelta un'altra rete di casa, o tolta
          extCambiata = false;
          nomeComune(true);
          WiFi.disconnect(true);
          stato = CERCA;
          subito = true;
          giri = 0;
          break;
        }
        bool c = WiFi.status() == WL_CONNECTED;
        if (c) {
          persaDa = millis();
          if (!eraCollegata) {
            Log.printf("Dentro la rete di casa: http://%s/ (segnale %d dBm)\n", WiFi.localIP().toString().c_str(),
                       WiFi.RSSI());
            flashLampo(40);
            collegataQui = true;
            extErr[0] = 0;
            oraNtpAvvia();
            giriCerca = 0;
            prossimaRicerca = millis() + 1500;
            prossimoGiro = millis() + EXT_RIPROVA_MS;
          }
          txtAggiorna();
          if ((int32_t)(millis() - prossimaRicerca) >= 0) {
            prossimaRicerca = millis() + EXT_CERCA_MS;
            cercaCompagne();
            nomeComune(false);
          }
          if ((int32_t)(millis() - prossimoGiro) >= 0) {
            prossimoGiro = millis() + EXT_RIPROVA_MS;
            uint8_t b[6];
            if (trovaCapo(b)) spingi(b);
          }
        } else if (millis() - persaDa > EXT_PERSA_MS) {
          uint8_t m = ultimoMotivo;
          if (collegataQui) snprintf(extErr, sizeof(extErr), "rete persa");
          else if (m == WIFI_REASON_NO_AP_FOUND) snprintf(extErr, sizeof(extErr), "rete non trovata");
          else snprintf(extErr, sizeof(extErr), "non riesco a entrare: password sbagliata?");
          Log.printf("Rete di casa: %s (motivo %u). Torno alla rete delle telecamere, riprovo tra %lu s\n", extErr, m,
                     (unsigned long)(EXT_RIPROVA_MS / 1000));
          nomeComune(true);
          WiFi.disconnect(true);
          stato = CERCA;
          giri = 0;
          extProssimo = millis() + EXT_RIPROVA_MS;
        }
        eraCollegata = c;
        vTaskDelay(pdMS_TO_TICKS(200));
        break;
      }
    }
  }
}

// Dal server HTTP (/api/ciao): il capo tiene l'elenco
void gruppoCiao(uint32_t ip, const char* mac, const char* nome, time_t ora, bool vera, bool corr, uint32_t fatti,
                uint32_t tot) {
  if (!oraVera()) oraImposta(ora, "un'altra telecamera");   // arriva solo se quella l'ha vera
  if ((stato != CAPO && stato != ESTERNA) || strlen(mac) != 17 || mioMac == mac) return;
  xSemaphoreTake(mtx, portMAX_DELAY);
  bool nuovo;
  Tel& t = posto(mac, nuovo);
  if (nuovo) Log.printf("Telecamera nuova nella rete: %s (%s)\n", nome, IPAddress(ip).toString().c_str());
  t.fidata = true;   // il messaggio era sigillato (http.cpp)
  t.ip = ip;
  strlcpy(t.nome, nome, sizeof(t.nome));
  t.visto = millis();
  t.vera = vera;
  t.corr = corr;
  t.fatti = fatti;
  t.tot = tot;
  xSemaphoreGive(mtx);
}

String gruppoElenco() {
  JsonDocument d;
  JsonArray a = d.to<JsonArray>();
  JsonObject io = a.add<JsonObject>();
  io["nome"] = nomeVisibile();
  io["ip"] = stato == CAPO ? String(CAPO_IP) : WiFi.localIP().toString();
  io["mac"] = mioMac;
  io["capo"] = stato == CAPO;
  io["io"] = true;
  {
    uint32_t f, t;
    correzioneAvanzamento(f, t);
    bool c = correzioneInCorso();
    io["pronta"] = oraVera() && !c;
    io["corr"] = c;
    io["fatti"] = f;
    io["tot"] = t;
  }
  if (stato == CAPO || stato == ESTERNA) {
    uint32_t sparita = stato == CAPO ? SPARITA_MS : EXT_SPARITA_MS;
    xSemaphoreTake(mtx, portMAX_DELAY);
    for (int k = 0; k < nTel; k++) {
      if (!tel[k].fidata || millis() - tel[k].visto > sparita) continue;
      JsonObject o = a.add<JsonObject>();
      o["nome"] = (const char*)tel[k].nome;
      o["ip"] = IPAddress(tel[k].ip).toString();
      o["mac"] = (const char*)tel[k].mac;
      o["capo"] = false;
      o["pronta"] = tel[k].vera && !tel[k].corr;
      o["corr"] = tel[k].corr;
      o["fatti"] = tel[k].fatti;
      o["tot"] = tel[k].tot;
    }
    xSemaphoreGive(mtx);
  }
  String s;
  serializeJson(d, s);
  return s;
}

void gruppoBegin() {
  mtx = xSemaphoreCreateMutex();
  radio = xSemaphoreCreateMutex();
  esp_read_mac(apMac, ESP_MAC_WIFI_SOFTAP);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  mioMac = WiFi.macAddress();
  wifiVivoFatto = [](bool) { battito(); };
  gp.begin("grp", false);
  strlcpy(extS, gp.getString("s", "").c_str(), sizeof(extS));
  strlcpy(extP, gp.getString("p", "").c_str(), sizeof(extP));
  extV = gp.getUInt("v", 0);
  if (extS[0]) Log.printf("Rete di casa scelta: \"%s\" (la cerco)\n", extS);
  WiFi.onEvent([](arduino_event_id_t, arduino_event_info_t i) { ultimoMotivo = i.wifi_sta_disconnected.reason; },
               ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  xTaskCreatePinnedToCore(task, "gruppo", 8192, nullptr, 1, nullptr, 0);
}

// Dopo MDNS.begin(): il servizio con cui le telecamere si trovano sulla rete di casa
void gruppoMdns() {
  MDNS.addService("cam-gruppo", "tcp", 80);
  txtMetti("m", mioMac);
}

// Impostazioni di fabbrica: si dimentica anche la rete di casa
void gruppoAzzera() {
  Preferences p;
  p.begin("grp", false);
  p.clear();
  p.end();
}
