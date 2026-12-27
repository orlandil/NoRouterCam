// NoRouterCam — firmware della telecamera. Descrizione in camera.h.
#include "camera.h"
#include <WiFi.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <sys/time.h>
#include <time.h>
#include <esp_sntp.h>
#include "riavvio.h"
#include "fabbrica.h"
#include "annuncio.h"
#include "configura.h"

// carta d'identità del firmware: l'aggiornamento dalla pagina accetta solo un .bin che la contiene (http.cpp)
static const char FW_ID[] = "TELECAMEREP1|" CAM_RUOLO "|";

CamConfig cfg = {60, 0, FRAMESIZE_SVGA, 12, 0};

// Ultimi messaggi di log (anche quelli dei driver ESP-IDF, es. la camera), letti da /api/log
#define LOG_SIZE 4096
static char logBuf[LOG_SIZE];
static size_t logPos = 0;
static bool logFull = false;
static uint32_t logTot = 0;  // byte scritti dall'avvio (per il log su microSD)
static portMUX_TYPE logMux = portMUX_INITIALIZER_UNLOCKED;

static void logAppend(const char* s, size_t n) {
  portENTER_CRITICAL(&logMux);
  for (size_t k = 0; k < n; k++) {
    logBuf[logPos++] = s[k];
    logTot++;
    if (logPos == LOG_SIZE) { logPos = 0; logFull = true; }
  }
  portEXIT_CRITICAL(&logMux);
}

// Durante un tentativo di montare la microSD i messaggi dei suoi driver non vanno nel log (con la scheda assente
// si ripeterebbero ogni 30 s) ma qui, da cui foto.cpp capisce la causa (scheda assente, non formattata...).
static volatile bool sdCattura = false;
static char sdCatturato[384];

void logSdCattura(bool on) {
  if (on) sdCatturato[0] = 0;
  sdCattura = on;
}
const char* logSdCatturato() { return sdCatturato; }

static int logVprintf(const char* fmt, va_list ap) {
  char tmp[256];
  va_list copy;
  va_copy(copy, ap);
  int n = vsnprintf(tmp, sizeof(tmp), fmt, copy);
  va_end(copy);
  if (sdCattura && (strstr(tmp, "sdmmc") || strstr(tmp, "vfs_fat") || strstr(tmp, "diskio"))) {
    strlcat(sdCatturato, tmp, sizeof(sdCatturato));
    return n;
  }
  if (n > 0) logAppend(tmp, n < (int)sizeof(tmp) ? n : sizeof(tmp) - 1);
  return vprintf(fmt, ap);
}

// Serial.print e i log di ESP-IDF finiscono anche nel buffer
class LogSerial : public Print {
 public:
  size_t write(uint8_t c) override { logAppend((const char*)&c, 1); return Serial.write(c); }
  size_t write(const uint8_t* b, size_t n) override { logAppend((const char*)b, n); return Serial.write(b, n); }
};

static LogSerial logSerial;
Print& Log = logSerial;

String logText() {
  String out;
  portENTER_CRITICAL(&logMux);
  size_t start = logFull ? logPos : 0, len = logFull ? LOG_SIZE : logPos;
  portEXIT_CRITICAL(&logMux);
  out.reserve(len);
  for (size_t k = 0; k < len; k++) out += logBuf[(start + k) % LOG_SIZE];
  return out;
}
// Byte del log arrivati dopo `cursore` (al massimo `max`); `persi` = byte già sovrascritti nel buffer
size_t logNuovo(uint32_t& cursore, char* out, size_t max, uint32_t& persi) {
  portENTER_CRITICAL(&logMux);
  persi = 0;
  if (logTot - cursore > LOG_SIZE) {
    persi = logTot - cursore - LOG_SIZE;
    cursore = logTot - LOG_SIZE;
  }
  size_t n = logTot - cursore;
  if (n > max) n = max;
  size_t start = (logPos + LOG_SIZE - (logTot - cursore) % LOG_SIZE) % LOG_SIZE;
  if (logTot - cursore == LOG_SIZE) start = logPos;
  for (size_t k = 0; k < n; k++) out[k] = logBuf[(start + k) % LOG_SIZE];
  cursore += n;
  portEXIT_CRITICAL(&logMux);
  return n;
}

static Preferences prefs;

#define ORA_SALVA_MS   (5UL * 60 * 1000)   // ogni quanto si ricorda l'ora (vera o provvisoria) per la prossima accensione
#define ORA_MARGINE_S  (ORA_SALVA_MS / 1000 + 60)   // l'ora provvisoria riparte oltre l'ultima foto possibile
static volatile bool vera = false;
static time_t provvInizio = 0;   // da quando c'è l'ora provvisoria (foto da correggere da qui in poi)
static uint32_t provvMillis = 0;  // millis() di provvInizio: l'ora provvisoria di adesso è provvInizio + il tempo passato
static SemaphoreHandle_t oraMtx;
static volatile bool ntpArrivata = false;
static volatile long ntpDelta = 0;  // ora da internet - ora provvisoria, al momento dell'arrivo

bool oraValida() { return time(nullptr) > 1735689600; }  // dopo il 1/1/2025
bool oraVera() { return vera; }

static String oraTesto(time_t t) {
  char b[32];
  struct tm tm;
  localtime_r(&t, &tm);
  strftime(b, sizeof(b), "%d/%m/%Y %H:%M:%S", &tm);
  return b;
}

// Data e ora della compilazione (__DATE__ "Dec 26 2026", __TIME__ "14:05:00"): l'ora provvisoria di una telecamera nuova
static time_t oraCompilazione() {
  static const char M[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
  struct tm t = {};
  char mese[4] = {__DATE__[0], __DATE__[1], __DATE__[2], 0};
  t.tm_mon = (strstr(M, mese) - M) / 3;
  t.tm_mday = atoi(__DATE__ + 4);
  t.tm_year = atoi(__DATE__ + 7) - 1900;
  t.tm_hour = atoi(__TIME__);
  t.tm_min = atoi(__TIME__ + 3);
  t.tm_sec = atoi(__TIME__ + 6);
  t.tm_isdst = -1;
  return mktime(&t);
}

static void oraProvvisoria() {
  time_t base = std::max<time_t>((time_t)prefs.getUInt("orafine", 0) + ORA_MARGINE_S, oraCompilazione());
  timeval tv = {base, 0};
  settimeofday(&tv, nullptr);
  provvInizio = base;
  provvMillis = millis();
  Log.printf("Ora provvisoria: %s (si corregge quando un telefono apre la pagina)\n", oraTesto(base).c_str());
}

static void oraRicorda() {
  static uint32_t ultima = 0;
  if (ultima && millis() - ultima < ORA_SALVA_MS) return;
  ultima = millis();
  if (oraValida()) prefs.putUInt("orafine", (uint32_t)time(nullptr));
}

// Ora da internet (rete di casa): SNTP la mette da sé e poi avvisa. Qui si annota soltanto di quanto è cambiata;
// le foto le fa correggere oraNtpGestisci (da loop() o da oraImposta), non il task della rete che chiama questa
static void ntpArrivo(timeval* tv) {
  if (vera || ntpArrivata) return;   // l'ora c'era già: SNTP la tiene giusta, le foto vanno bene così
  time_t stima = provvInizio + (time_t)((millis() - provvMillis) / 1000);
  ntpDelta = (long)(tv->tv_sec - stima);
  ntpArrivata = true;
}

void oraNtpAvvia() {
  static bool fatto = false;
  if (fatto) return;
  fatto = true;
  sntp_set_time_sync_notification_cb(ntpArrivo);
  configTzTime(CAM_TZ, "pool.ntp.org", "time.google.com");
  Log.println("Ora: la chiedo a internet");
}

static void oraNtpGestisci() {
  if (!ntpArrivata) return;
  ntpArrivata = false;
  if (vera) return;
  time_t ora = time(nullptr);
  if (provvInizio) archivioCorreggi(provvInizio, ora - ntpDelta, ntpDelta);
  vera = true;
  prefs.putUInt("orafine", (uint32_t)ora);
  Log.printf("Ora da internet: %s (era provvisoria, differenza %ld s)\n", oraTesto(ora).c_str(), (long)ntpDelta);
}

// Ora vera da un telefono/PC (pagina) o da un'altra telecamera. La prima volta si sostituisce quella provvisoria e
// si correggono le foto già salvate; dopo si cambia solo se è lontana più di un minuto (piccoli scarti tra un
// telefono e l'altro non fanno saltare i nomi delle foto).
void oraImposta(time_t t, const char* da) {
  if (t < 1735689600) return;
  xSemaphoreTake(oraMtx, portMAX_DELAY);
  oraNtpGestisci();   // se intanto è arrivata da internet, prima quella
  time_t ora = time(nullptr);
  bool prima = !vera;
  if (!prima && llabs((long long)(t - ora)) < 60) {
    xSemaphoreGive(oraMtx);
    return;
  }
  if (prima && provvInizio) archivioCorreggi(provvInizio, ora, (long)(t - ora));   // prima di cambiare l'ora
  timeval tv = {t, 0};
  settimeofday(&tv, nullptr);
  vera = true;
  prefs.putUInt("orafine", (uint32_t)t);
  xSemaphoreGive(oraMtx);
  Log.printf("Ora impostata da %s: %s%s\n", da, oraTesto(t).c_str(),
             prima ? String(" (era provvisoria, differenza " + String((long)(t - ora)) + " s)").c_str() : "");
}

// Impostazioni salvate: quelle di adesso o quelle di prima del 2026-12-07 (più corte: niente specchio né regolazioni;
// "capovolta" voleva dire ruotata di 180°, cioè ribaltata e specchiata). Di un'altra lunghezza: ignorate.
void cfgCarica(const uint8_t* p, size_t len) {
  if (len == sizeof(cfg)) {
    memcpy(&cfg, p, sizeof(cfg));
  } else if (len == CAMCFG_V1) {
    memcpy(&cfg, p, CAMCFG_V1);
    cfg.specchiata = cfg.capovolta;
    cfg.regMask = 0;
  } else {
    return;
  }
  cfg.capovolta = cfg.capovolta ? 1 : 0;
  cfg.specchiata = cfg.specchiata ? 1 : 0;
  cfg.regMask &= (1UL << R_NUM) - 1;
}

// ---- impostazioni di fabbrica ----
// Cancella password, rete di casa, nome scelto, impostazioni dell'immagine e movimento. Restano il firmware e le foto sulla microSD.
static volatile bool azzeramento = false;   // da qui al riavvio nessuno deve riscrivere le impostazioni
static volatile bool fabbricaChiesta = false;
static uint32_t fabbricaAlle = 0;

static bool impostazioniAzzera() {
  azzeramento = true;
  bool ok = true;
  for (const char* k : {"nome", "cfg", "mov"})
    if (prefs.isKey(k) && !prefs.remove(k)) ok = false;
  azzeramento = false;
  gruppoAzzera();
  sicAzzera();   // anche le password: si ricomincia dalla prima accensione
  Log.println(ok ? "Impostazioni di fabbrica ripristinate" : "Impostazioni di fabbrica: cancellazione non riuscita");
  return ok;
}

// Dalla pagina (task del server HTTP): lo fa loop() dopo aver dato il tempo alla risposta di partire
void fabbricaChiedi() {
  fabbricaAlle = millis() + 700;
  fabbricaChiesta = true;
}

volatile uint32_t riavvioChiesto = 0;   // millis() del riavvio dopo il cambio di password (http.cpp)

static void serviceFabbrica() {
  fabbricaPoll();
  if (!fabbricaChiesta || (int32_t)(millis() - fabbricaAlle) < 0) return;
  fabbricaChiesta = false;
  if (!impostazioniAzzera()) return;
  azzeramento = true;
  riavvia();
}

void configSave() {
  if (azzeramento) return;
  prefs.putBytes("cfg", &cfg, sizeof(cfg));
  prefs.putBytes("mov", &mcfg, sizeof(mcfg));
}

// Nome scelto, già ripulito ("" = nessuno): compare nella pagina d'insieme e vale come http://<nome>.local
void nomeSalva(const char* n) {
  if (!strcmp(n, annuncioScelto)) return;
  prefs.putString("nome", n);
  strlcpy(annuncioScelto, n, sizeof(annuncioScelto));
  annuncioRifai = true;
}

String nomeVisibile() { return annuncioScelto[0] ? String(annuncioScelto) : String(annuncioUnico); }

void setup() {
  if (FLASH_LED >= 0) {
    pinMode(FLASH_LED, OUTPUT);
    digitalWrite(FLASH_LED, LOW);
  }
#ifdef CAM_RGB_PIN
  rgbLedWrite(CAM_RGB_PIN, 0, 0, 0);  // spenti: dopo un aggiornamento potrebbero essere rimasti accesi
#endif
#ifdef CAM_LED_PIN
  pinMode(CAM_LED_PIN, OUTPUT);
  digitalWrite(CAM_LED_PIN, LOW);
#endif
  Serial.begin(115200);
  esp_log_set_vprintf(logVprintf);
  esp_log_level_set("*", ESP_LOG_WARN);  // errori e avvisi dei driver anche nel log di /api/log
  delay(300);
  Log.printf("\nNoRouterCam\n%s\n", FW_ID);
  {
    static const char* const MOTIVI[] = {"sconosciuto", "accensione", "esterno", "software", "crash", "watchdog interrupt",
                                         "watchdog task", "watchdog", "deep sleep", "calo di tensione", "SDIO"};
    int m = (int)esp_reset_reason();
    Log.printf("Motivo dell'avvio: %s (%d)\n", m >= 0 && m <= 10 ? MOTIVI[m] : "altro", m);
  }
  setenv("TZ", CAM_TZ, 1);
  tzset();

  prefs.begin("cam", false);
  oraMtx = xSemaphoreCreateMutex();
  // RST: un colpetto di flash a ogni pressione contata (quindi anche a ogni accensione); alla quinta di fila una
  // serie di lampi e si riparte come nuova
  if (fabbricaPressioni()) {
    Log.println("RST premuto 5 volte: impostazioni di fabbrica");
    for (int k = 0; k < 6; k++) {
      flashLampo(120);
      delay(130);
    }
    impostazioniAzzera();
  } else if (fabbricaAperta) {
    flashLampo(60);
  }
  {
    uint8_t b[sizeof(cfg)];
    size_t n = prefs.getBytesLength("cfg");
    if (n <= sizeof(b) && prefs.getBytes("cfg", b, n) == n) cfgCarica(b, n);
  }
  if (prefs.getBytesLength("mov") == sizeof(mcfg)) prefs.getBytes("mov", &mcfg, sizeof(mcfg));
  oraProvvisoria();

  sicBegin();
  if (!sicConfigurata()) {   // niente foto e niente pagine finché non ci sono le password
    configuraBegin();
    return;
  }

  if (!psramFound()) Log.println("ATTENZIONE: PSRAM non trovata");
  delay(700);  // all'accensione il sensore ha bisogno di un attimo prima di rispondere
  if (!camBegin()) Log.println("La camera non e' partita: riprovo ogni 10 s");
  archivioBegin();

  WiFi.persistent(false);
  annuncioNomi(CAM_HOSTNAME, prefs.getString("nome", ""));
  WiFi.setHostname(annuncioUnico);
  gruppoBegin();   // rete delle telecamere (task suo)
  if (MDNS.begin(annuncioUnico)) {
    annuncioServizi();
    gruppoMdns();
  }
  Log.printf("Nome: %s\n", nomeVisibile().c_str());
  httpBegin();
}

void loop() {
  serviceFabbrica();
  if (!sicConfigurata()) {
    configuraPoll();
    delay(5);
    return;
  }
  if (riavvioChiesto && (int32_t)(millis() - riavvioChiesto) >= 0) riavvia();
  annuncioPoll();
  oraRicorda();
  if (ntpArrivata) {
    xSemaphoreTake(oraMtx, portMAX_DELAY);
    oraNtpGestisci();
    xSemaphoreGive(oraMtx);
  }
  delay(5);
}
