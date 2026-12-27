// NoRouterCam — password, accesso alle pagine e messaggi protetti tra telecamere (sicurezza.cpp).
//
// Tre dati scelti da chi la usa alla prima accensione (configura.cpp), uguali su tutte le telecamere di un gruppo:
//   nome della rete, password della rete (WPA2: è sull'etichetta), password d'accesso (NON è sull'etichetta).
// Dalla password d'accesso si ricava K = PBKDF2-HMAC-SHA256(password, "telecamere|" + nome della rete, SIC_GIRI) e si
// salva solo K. Da K quattro chiavi: accesso (prove), gettone (chi è entrato), pagina e telecamere (messaggi).
//   - entrare: la telecamera dà un numero usa e getta, il browser risponde con HMAC(accesso, "entra|" + numero): la
//     password non passa mai in rete. In cambio riceve un gettone, valido 30 giorni su tutte le telecamere del gruppo;
//   - aggiornamento, impostazioni di fabbrica: la password si richiede (una prova legata all'azione);
//   - rete di casa, cambio password, messaggi tra telecamere: sigillati (lib/comune/cripto.h) con un numero usa e getta.
// Non c'è HTTPS: chi è già dentro la rete e intercetta il traffico può vedere le immagini (vedi README, Sicurezza).
#pragma once
#include <Arduino.h>
#include <string>

#define SIC_GIRI        50000
#define SIC_PASS_MIN    10
#define SIC_RETE_MAX    24     // nome e password della rete devono stare nel QR dell'etichetta
#define SIC_PASS_MAX    40

void sicBegin();
bool sicConfigurata();
const char* sicRete();
const char* sicRetePass();
void sicChiave(const String& rete, const String& accesso, uint8_t* k);   // PBKDF2: circa un secondo
bool sicSalva(const char* rete, const char* pass, const uint8_t* k);     // vale dal prossimo avvio
void sicUsa(const uint8_t* k);                                           // chiavi in uso (anche per la prova in configura.cpp)
void sicAzzera();
const char* sicReteErrore(const String& s);     // nullptr = va bene
const char* sicPassErrore(const String& p);

String sicNumero();                                                      // numero usa e getta (vale un minuto)
bool sicNumeroUsa(const std::string& n);
bool sicProva(const String& n, const char* azione, const String& prova);
String sicGettone();
bool sicGettoneOk(const String& g);

enum SicChi : uint8_t { SIC_PAGINA, SIC_TELECAMERE };
String sicSigilla(SicChi chi, const std::string& ctx, const String& testo);
bool sicApri(SicChi chi, const std::string& ctx, const std::string& s, String& testo);

uint32_t sicAttesa(uint32_t ip);          // secondi da aspettare dopo troppe password sbagliate (0 = può provare)
void sicEsito(uint32_t ip, bool ok);
