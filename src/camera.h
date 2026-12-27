// NoRouterCam — firmware della telecamera (ESP32-CAM AI-Thinker o ESP32-S3-CAM, con PSRAM e microSD).
// Nato dalla telecamera di ESP-NOW Home, ma senza router e senza centrale: le telecamere si organizzano da sole.
//
//   gruppo.cpp     la rete delle telecamere: la prima che si accende la crea (è il "capo", sempre 192.168.4.1), le altre
//                  ci entrano; se il capo si spegne un'altra prende il suo posto. Il capo tiene l'elenco di tutte e
//                  fa da portale: chi si collega alla rete (QR dell'etichetta) si trova davanti la pagina d'insieme.
//   foto.cpp       camera, microSD, foto periodiche in /AAAAMMGG/HH/HHMMSS.jpg, pulizia dei giorni vecchi, archivio
//   http.cpp       porta 80: pagina d'insieme (/), pagina della telecamera (/cam), /foto.jpg, API
//                  porta 81: /stream, diretta MJPEG (un solo spettatore alla volta)
//   main.cpp       log, impostazioni, avvio
//   sicurezza.cpp  password, accesso alle pagine, messaggi protetti tra telecamere (sicurezza.h)
//   configura.cpp  prima accensione: scelta di rete e password
//   movimento.cpp  rilevamento del movimento confrontando le foto, raffiche in /AAAAMMGG/EV/HHMMSS/NNN.jpg
//
// Senza internet non c'è l'ora: la dà il primo telefono o PC che apre la pagina, e le telecamere se la passano.
// Facoltativa una rete WiFi di casa (scelta dalla pagina d'insieme): se c'è entrano in quella e l'ora arriva da internet.
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include "esp_camera.h"
#include <esp_http_server.h>
#include "sicurezza.h"

#define CAM_RUOLO    "telecamere"
#define CAM_HOSTNAME "telecamera"            // http://telecamera-xxxx.local (cifre del MAC)
// La rete delle telecamere: nome e password scelti alla prima accensione (configura.cpp, sicurezza.h)
#define RETE_NOME    sicRete()
#define RETE_PASS    sicRetePass()
#ifndef RETE_CANALE
#define RETE_CANALE  6
#endif
#define CAPO_IP      "192.168.4.1"
#define CAM_TZ       "CET-1CEST,M3.5.0,M10.5.0/3"
// Scheda: AI-Thinker ESP32-CAM (predefinita) oppure ESP32-S3-CAM N16R8 (-DCAM_BOARD_S3, schema Freenove / S3-EYE)
#ifndef CAM_FLASH_PIN
#ifdef CAM_BOARD_S3
#define CAM_FLASH_PIN -1    // la S3-CAM non ha un LED flash: fa da flash il LED RGB (CAM_RGB_PIN) in bianco
#define CAM_LED_PIN    2    // LED "IO2": spento all'avvio, acceso solo mentre salva una foto sulla microSD
#define CAM_RGB_PIN    48   // LED RGB (WS2812/SK6812): dopo un riavvio via software può restare acceso
#else
#define CAM_FLASH_PIN 4
#endif
#endif
#define FLASH_LED CAM_FLASH_PIN
void flashSet(bool on);            // niente se la scheda non ha il flash
void flashLampo(uint32_t ms);      // lampo debole (segnali all'avvio)
bool flashAcceso();                // acceso a mano dalla pagina
void flashRespiro();               // battito: un respiro del flash (sale e scende in 1 s), senza aspettare

struct CamConfig {
  uint16_t intervallo;   // secondi tra due foto salvate (0 = nessun salvataggio continuo)
  uint16_t giorni;       // giorni da tenere sulla microSD (0 = finché c'è spazio)
  uint8_t  risoluzione;  // framesize_t (FRAMESIZE_SVGA, ...)
  uint8_t  qualita;      // JPEG 4-63 (più basso = migliore e più pesante)
  uint8_t  capovolta;    // 1 = ribaltata sottosopra (vflip). Fino al 2026-12 era "ruotata di 180°" (con lo specchio)
  // ---- dal 2026-12-07 (prima la struttura era lunga CAMCFG_V1: si carica lo stesso, vedi cfgCarica) ----
  uint8_t  specchiata;   // 1 = specchiata destra ↔ sinistra (hmirror)
  uint8_t  spare[2];
  uint32_t regMask;      // bit i = regolazione i scelta dall'utente; le altre restano come le lascia il driver
  int16_t  reg[22];      // valori delle regolazioni (indici Reg qui sotto)
};
#define CAMCFG_V1 8      // sizeof(CamConfig) fino al 2026-12-06
// Regolazioni dell'immagine (pagina della telecamera → Regolazioni). Nell'ordine in cui si applicano: l'automatico
// prima del valore a mano. Quali esistono e i loro limiti dipendono dal sensore (camRegLimiti in foto.cpp).
enum Reg : uint8_t {
  R_LUM, R_CONTR, R_SAT, R_NITID, R_RUMORE, R_EFFETTO,  // immagine
  R_AWB, R_AWB_GAIN, R_WB_MODO,                          // bilanciamento del bianco
  R_AEC, R_AEC2, R_AE_LIV, R_AEC_VAL,                    // esposizione
  R_AGC, R_AGC_GAIN, R_GAIN_MAX,                         // guadagno
  R_BPC, R_WPC, R_GAMMA, R_LENTE, R_DCW, R_BARRE,        // avanzate
  R_NUM
};
static_assert(R_NUM == sizeof(((CamConfig*)0)->reg) / sizeof(int16_t), "CamConfig.reg: aggiornare la dimensione");
void cfgCarica(const uint8_t* p, size_t len);  // da NVS o copia di riserva, anche nel formato vecchio (main.cpp)
extern CamConfig cfg;

// Rilevamento del movimento (salvato a parte in NVS "mov"). Zona: griglia MOV_ZC x MOV_ZR, bit riga*MOV_ZC+colonna
#define MOV_ZC 8
#define MOV_ZR 6
#define MOV_ZONA_TUTTA ((1ULL << (MOV_ZC * MOV_ZR)) - 1)
#define MOV_RAFFICA_MAX_S 300  // una raffica dura al massimo 5 minuti

struct MovConfig {
  uint8_t  attivo;       // 1 = rileva il movimento
  uint8_t  sensibilita;  // 1 (poca) .. 10 (tanta)
  uint16_t durata;       // secondi di raffica dopo l'ultimo movimento
  uint8_t  fps;          // foto al secondo nella raffica (1 o 2)
  uint8_t  spare[3];
  uint64_t zona;         // celle controllate (0 = tutte)
};
extern MovConfig mcfg;
void configSave();
extern volatile uint32_t riavvioChiesto;   // millis() del riavvio chiesto (0 = nessuno)
void fabbricaChiedi();    // impostazioni di fabbrica e riavvio, tra un attimo (main.cpp; anche con RST 5 volte: fabbrica.h)

// ---- main.cpp ----
// Ora: senza internet all'accensione non si sa. Si parte subito con un'ora PROVVISORIA (l'ultima nota, salvata ogni
// 5 minuti, più un margine) che va avanti normalmente: foto e movimenti si salvano lo stesso. Quando arriva l'ora vera
// (un telefono apre la pagina, o un'altra telecamera che ce l'ha) le foto salvate con l'ora provvisoria si rinominano
// spostandole della differenza (archivioCorreggi). Tra le telecamere passa solo l'ora vera.
bool oraValida();                            // c'è un'ora (vera o provvisoria): si possono salvare foto
bool oraVera();                              // l'ora l'ha data un telefono/PC (o un'altra telecamera che ce l'aveva)
void oraImposta(time_t t, const char* da);   // ora vera arrivata da un telefono/PC o da un'altra telecamera
void oraNtpAvvia();                          // sulla rete di casa: l'ora arriva da internet (una volta basta)
void nomeSalva(const char* n);             // nome scelto (già ripulito): compare nella pagina d'insieme
String nomeVisibile();                     // nome scelto, altrimenti "telecamera-xxxx"
String logText();
size_t logNuovo(uint32_t& cursore, char* out, size_t max, uint32_t& persi);  // per il log su microSD (foto.cpp)
void logSdCattura(bool on);        // messaggi dei driver della microSD trattenuti (vedi main.cpp)
const char* logSdCatturato();
#define LOG_SD      "/log.txt"          // log sulla microSD, con data e ora a ogni riga
#define LOG_SD_OLD  "/log-vecchio.txt"  // oltre LOG_SD_MAX il file diventa questo (si tengono al massimo 2 file)
#define LOG_SD_MAX  (1024UL * 1024)
extern Print& Log;                 // come Serial, ma finisce anche in /api/log                  // ultimi ~4 KB di log (anche dei driver), per /api/log

// ---- foto.cpp ----
bool camBegin();
void camApplyConfig(bool riavvia = false);  // risoluzione, qualità, orientamento, regolazioni (riavvia: torna ai
                                            // valori del driver per le regolazioni non scelte)
bool camRegNome(const char* nome, int& i);  // "lum" → R_LUM
bool camRegLimiti(int i, int& lo, int& hi); // false = il sensore non ce l'ha
void camRegJson(JsonObject o);              // per /api/stato: valori attuali e limiti di ogni regolazione
camera_fb_t* camGrab();            // nullptr se non riesce; restituire con camRelease()
void camRelease(camera_fb_t* fb);
void camStatoJson(JsonObject o);   // ok, errore d'avvio, foto non riuscite, sensore
bool sdPronta();
const char* sdErrore();            // perché la microSD non è pronta ("" se lo è)
uint64_t sdTotale();
uint64_t sdUsata();
void sdInfoJson(JsonObject o);     // per /api/stato: tipo, giorni in archivio, dal, log (KB)
void archivioBegin();              // task delle foto periodiche
uint32_t fotoSalvate();            // dall'avvio
String ultimaFoto();               // percorso dell'ultima foto salvata
String listaGiorni();              // JSON ["20261126", ...] (dal più recente)
String listaOre(const String& g);  // JSON [{"ora":"20","n":60}, ...]
String listaFoto(const String& g, const String& h);  // JSON ["201500", ...]
bool nomeValido(const String& s, int cifre);
bool scriviFoto(const char* path, camera_fb_t* fb);  // con il LED IO2 acceso durante la scrittura
String listaEventi(const String& g);                // JSON [{"ora":"143022","n":40}, ...] (dal più recente)
String listaEvento(const String& g, const String& e);  // JSON ["000", "001", ...]
// Cancellazione a richiesta (pagina → Impostazioni → Generali → Cancella): foto periodiche e raffiche del movimento
// scattate da `da` in poi (0 = tutto) e/o le righe del log su microSD scritte da `da` in poi. La fa il task
// dell'archivio a piccoli passi (intanto non salva foto); false = ce n'è già una in corso.
bool cancellaAvvia(time_t da, bool foto, bool log);
// Ora vera arrivata: foto e raffiche salvate tra da e a (ora provvisoria) si spostano di delta secondi. La fa il task
// dell'archivio (intanto non salva foto).
void archivioCorreggi(time_t da, time_t a, long delta);
// Correzione in corso o in attesa (una raffica sta finendo): la pagina della telecamera intanto non si apre
bool correzioneInCorso();
void correzioneAvanzamento(uint32_t& fatti, uint32_t& totale);   // totale 0 = sta ancora facendo l'elenco
void cancellaJson(JsonObject o);   // per /api/stato: attiva, file cancellati, fatta (almeno una dall'avvio)

// ---- movimento.cpp (chiamate dal task dell'archivio) ----
void movimentoPasso();
void movReset();                   // sfondo da rifare (impostazioni cambiate)
bool movInCorso();
void movStatoJson(JsonObject o);

// ---- http.cpp ----
void httpBegin();
void httpReg(httpd_handle_t s, const char* uri, httpd_method_t m, esp_err_t (*h)(httpd_req_t*));
bool leggiCorpo(httpd_req_t* r, size_t max, String& out);   // corpo di una POST

// ---- gruppo.cpp (la rete delle telecamere) ----
void gruppoBegin();
// Messaggio sigillato a un'altra telecamera (/api/ciao): 200 = out è la sua risposta (verificata), 403 = password
// d'accesso diversa, altro = non risponde
int telecameraChiama(const String& host, JsonDocument& in, JsonDocument& out);
void gruppoEstranea(uint32_t ip);  // qualcuno ha provato a entrare nel gruppo con un'altra password d'accesso
bool gruppoEstraneaVista();        // negli ultimi 2 minuti
bool gruppoCapo();                 // questa telecamera ha creato la rete (è 192.168.4.1)
bool gruppoCollegata();            // capo, oppure dentro la rete del capo
// il capo riceve il segno di vita, con lo stato dell'ora: vera = ha l'ora vera; corr = sta correggendo le foto
void gruppoCiao(uint32_t ip, const char* mac, const char* nome, time_t ora, bool vera, bool corr, uint32_t fatti,
                uint32_t tot);
// JSON per /api/telecamere: [{nome, ip, mac, capo, pronta, corr, fatti, tot}]; pronta = ora vera e foto già corrette
String gruppoElenco();
int gruppoRssi();                  // segnale verso il capo o il router (0 = è il capo o non collegata)
void gruppoMdns();                 // dopo MDNS.begin()
// Rete WiFi di casa (facoltativa): se c'è le telecamere entrano in quella invece di creare la loro
bool gruppoEsternaAttiva();        // adesso è sulla rete di casa
bool gruppoEsterna(const char* s, const char* p, uint32_t v);  // scelta (s vuoto = nessuna); si tiene se v è più nuova
void gruppoEsternaJson(JsonObject o, bool pass);  // es, ev (+ ep con pass; + attiva, errore senza)
String gruppoReti();               // JSON [{s, r, c}]: le reti WiFi intorno, dalla più forte
void gruppoAzzera();               // impostazioni di fabbrica: dimentica la rete di casa
