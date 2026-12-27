// NoRouterCam — password, accesso e messaggi protetti. Descrizione in sicurezza.h.
#include "sicurezza.h"
#include "cripto.h"
#include "camera.h"
#include <Preferences.h>
#include <esp_random.h>

static char rete[33] = "", pass[65] = "";
static bool pronta = false;
static uint8_t kAccesso[32], kGettone[32], kMsg[2][32];
static SemaphoreHandle_t mtx;

#define NUMERI      16
#define NUMERO_MS   60000
static struct { char n[33]; uint32_t t; } numeri[NUMERI];
static int prossimo = 0;

// Password sbagliate: dopo 5 di fila dallo stesso indirizzo si aspetta (30 s, poi il doppio, fino a 15 minuti)
#define GRATIS      5
#define INDIRIZZI   16
static struct { uint32_t ip, fino, visto; uint8_t errori; } chi[INDIRIZZI];
#define GETTONE_S   (30UL * 86400)

static std::string s2(const String& s) { return std::string(s.c_str(), s.length()); }

void sicUsa(const uint8_t* k) {
  hmac(k, "accesso", kAccesso);
  hmac(k, "gettone", kGettone);
  hmac(k, "pagina", kMsg[SIC_PAGINA]);
  hmac(k, "telecamere", kMsg[SIC_TELECAMERE]);
}

void sicBegin() {
  mtx = xSemaphoreCreateMutex();
  Preferences p;
  p.begin("sic", false);
  strlcpy(rete, p.getString("s", "").c_str(), sizeof(rete));
  strlcpy(pass, p.getString("p", "").c_str(), sizeof(pass));
  uint8_t k[32];
  pronta = rete[0] && pass[0] && p.getBytesLength("k") == 32 && p.getBytes("k", k, 32) == 32;
  p.end();
  if (pronta) sicUsa(k);
}

bool sicConfigurata() { return pronta; }
const char* sicRete() { return rete; }
const char* sicRetePass() { return pass; }

void sicChiave(const String& r, const String& accesso, uint8_t* k) { pbkdf2(s2(accesso), "telecamere|" + s2(r), SIC_GIRI, k); }

bool sicSalva(const char* r, const char* pw, const uint8_t* k) {
  Preferences p;
  if (!p.begin("sic", false)) return false;
  bool ok = p.putBytes("k", k, 32) == 32 && p.putString("p", pw) && p.putString("s", r);
  p.end();
  return ok;
}

void sicAzzera() {
  Preferences p;
  p.begin("sic", false);
  p.clear();
  p.end();
}

// Solo caratteri che stanno in un QR WiFi senza complicazioni
static bool ammessi(const String& s) {
  for (char c : s) if (c < 32 || c > 126 || strchr("\\;,:\"", c)) return false;
  return true;
}
const char* sicReteErrore(const String& s) {
  if (!s.length() || s.length() > SIC_RETE_MAX || s[0] == ' ' || s.endsWith(" ")) return "nome della rete: da 1 a 24 caratteri";
  return ammessi(s) ? nullptr : "caratteri non permessi nella rete: accenti \\ ; , : \"";
}
const char* sicPassErrore(const String& p) {
  if (p.length() < SIC_PASS_MIN || p.length() > SIC_PASS_MAX) return "password della rete: da 10 a 40 caratteri";
  return ammessi(p) ? nullptr : "caratteri non permessi nella rete: accenti \\ ; , : \"";
}

static std::string casuale(size_t n) {
  uint8_t b[32];
  esp_fill_random(b, n);
  return hexDa(b, n);
}

String sicNumero() {
  std::string n = casuale(16);
  xSemaphoreTake(mtx, portMAX_DELAY);
  strlcpy(numeri[prossimo].n, n.c_str(), sizeof(numeri[0].n));
  numeri[prossimo].t = millis();
  prossimo = (prossimo + 1) % NUMERI;
  xSemaphoreGive(mtx);
  return n.c_str();
}

bool sicNumeroUsa(const std::string& n) {
  if (n.size() != 32) return false;
  bool ok = false;
  xSemaphoreTake(mtx, portMAX_DELAY);
  for (auto& x : numeri)
    if (x.n[0] && n == x.n) {
      ok = millis() - x.t < NUMERO_MS;
      x.n[0] = 0;
    }
  xSemaphoreGive(mtx);
  return ok;
}

bool sicProva(const String& n, const char* azione, const String& prova) {
  if (!pronta || !sicNumeroUsa(s2(n))) return false;
  uint8_t m[32];
  hmac(kAccesso, std::string(azione) + "|" + s2(n), m);
  return ugualeFisso(hexDa(m, 32), s2(prova));
}

// Gettone: ora (8 cifre hex) + 8 byte a caso + firma di 16 byte. Non si tiene l'elenco: cambiando password cambia la
// chiave e nessuno vale più
static std::string firmaGettone(const std::string& d) {
  uint8_t m[32];
  hmac(kGettone, d, m);
  return hexDa(m, 16);
}
String sicGettone() {
  char t[9];
  snprintf(t, sizeof(t), "%08lx", (unsigned long)(uint32_t)time(nullptr));
  std::string d = t + casuale(8);
  return (d + firmaGettone(d)).c_str();
}
bool sicGettoneOk(const String& g) {
  if (!pronta || g.length() != 56) return false;
  std::string s = s2(g), d = s.substr(0, 24);
  if (!ugualeFisso(firmaGettone(d), s.substr(24))) return false;
  uint32_t t = strtoul(d.substr(0, 8).c_str(), nullptr, 16);
  return !oraVera() || (int64_t)time(nullptr) - t < (int64_t)GETTONE_S;
}

String sicSigilla(SicChi c, const std::string& ctx, const String& testo) {
  uint8_t iv[16];
  esp_fill_random(iv, sizeof(iv));
  return sigilla(kMsg[c], ctx, s2(testo), iv).c_str();
}
bool sicApri(SicChi c, const std::string& ctx, const std::string& s, String& testo) {
  std::string t;
  if (!dissigilla(kMsg[c], ctx, s, t)) return false;
  testo = t.c_str();
  return true;
}

uint32_t sicAttesa(uint32_t ip) {
  uint32_t r = 0;
  xSemaphoreTake(mtx, portMAX_DELAY);
  for (auto& x : chi)
    if (x.errori >= GRATIS && x.ip == ip && (int32_t)(x.fino - millis()) > 0) r = (x.fino - millis()) / 1000 + 1;
  xSemaphoreGive(mtx);
  return r;
}

void sicEsito(uint32_t ip, bool ok) {
  xSemaphoreTake(mtx, portMAX_DELAY);
  int k = -1, vecchio = 0;
  for (int i = 0; i < INDIRIZZI; i++) {
    if (chi[i].errori && chi[i].ip == ip) k = i;
    if (!chi[i].errori) vecchio = i;
    else if (chi[vecchio].errori && (int32_t)(chi[i].visto - chi[vecchio].visto) < 0) vecchio = i;
  }
  if (ok) {
    if (k >= 0) chi[k].errori = 0;
  } else {
    if (k < 0) { k = vecchio; chi[k].errori = 0; }
    chi[k].ip = ip;
    chi[k].visto = millis();
    if (chi[k].errori < 20) chi[k].errori++;
    if (chi[k].errori >= GRATIS) {
      uint32_t s = std::min<uint32_t>(30UL << (chi[k].errori - GRATIS), 900);
      chi[k].fino = millis() + s * 1000;
      Log.printf("Accesso: %u password sbagliate da %s, aspetta %lu s\n", chi[k].errori, IPAddress(ip).toString().c_str(), (unsigned long)s);
    }
  }
  xSemaphoreGive(mtx);
}
