// SHA-256, HMAC, PBKDF2 e messaggi sigillati, senza dipendere dal framework: lo stesso file si prova sul PC
// (tools/prova_cripto.py) contro hashlib e contro la versione JavaScript delle pagine (src/sicurezza_js.h).
//
// Messaggio sigillato = cifratura con HMAC in modo contatore, poi HMAC di tutto (encrypt-then-MAC):
//   E = HMAC(chiave, "cifra"), M = HMAC(chiave, "firma"), blocco i = HMAC(E, iv || i su 4 byte)
//   testo = hex(iv, 16 byte) hex(cifrato) hex(HMAC(M, contesto || 0 || iv || cifrato))
#pragma once
#include <stdint.h>
#include <string.h>
#include <string>

struct Sha256 {
  uint32_t h[8];
  uint8_t b[64];
  uint64_t tot;
  Sha256() { inizia(); }
  void inizia() {
    static const uint32_t I[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(h, I, sizeof(h));
    tot = 0;
  }
  static uint32_t r(uint32_t x, int n) { return x >> n | x << (32 - n); }
  void blocco(const uint8_t* p) {
    static const uint32_t K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
        0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
        0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
        0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
        0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
        0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t w[64], a[8];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | p[4 * i + 1] << 16 | p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++)
      w[i] = w[i - 16] + w[i - 7] + (r(w[i - 15], 7) ^ r(w[i - 15], 18) ^ w[i - 15] >> 3) + (r(w[i - 2], 17) ^ r(w[i - 2], 19) ^ w[i - 2] >> 10);
    memcpy(a, h, sizeof(a));
    for (int i = 0; i < 64; i++) {
      uint32_t t1 = a[7] + (r(a[4], 6) ^ r(a[4], 11) ^ r(a[4], 25)) + ((a[4] & a[5]) ^ (~a[4] & a[6])) + K[i] + w[i];
      uint32_t t2 = (r(a[0], 2) ^ r(a[0], 13) ^ r(a[0], 22)) + ((a[0] & a[1]) ^ (a[0] & a[2]) ^ (a[1] & a[2]));
      memmove(a + 1, a, 7 * sizeof(uint32_t));
      a[4] += t1;
      a[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) h[i] += a[i];
  }
  void metti(const void* d, size_t n) {
    const uint8_t* p = (const uint8_t*)d;
    while (n--) {
      b[tot++ & 63] = *p++;
      if (!(tot & 63)) blocco(b);
    }
  }
  void fine(uint8_t* out) {
    uint64_t bit = tot * 8;
    uint8_t x = 0x80;
    metti(&x, 1);
    x = 0;
    while ((tot & 63) != 56) metti(&x, 1);
    for (int i = 7; i >= 0; i--) { x = bit >> (8 * i); metti(&x, 1); }
    for (int i = 0; i < 32; i++) out[i] = h[i / 4] >> (24 - 8 * (i % 4));
  }
};

struct Hmac {
  Sha256 in, out;
  Hmac(const uint8_t* k, size_t n) {
    uint8_t c[64] = {}, x[64];
    if (n > 64) { Sha256 s; s.metti(k, n); s.fine(c); } else memcpy(c, k, n);
    for (int i = 0; i < 64; i++) x[i] = c[i] ^ 0x36;
    in.metti(x, 64);
    for (int i = 0; i < 64; i++) x[i] = c[i] ^ 0x5c;
    out.metti(x, 64);
  }
  void metti(const void* d, size_t n) { in.metti(d, n); }
  void fine(uint8_t* r) { uint8_t t[32]; in.fine(t); out.metti(t, 32); out.fine(r); }
};

inline void hmac(const uint8_t* k, const std::string& m, uint8_t* r) { Hmac h(k, 32); h.metti(m.data(), m.size()); h.fine(r); }

inline void pbkdf2(const std::string& pass, const std::string& sale, uint32_t giri, uint8_t* r) {
  const Hmac base((const uint8_t*)pass.data(), pass.size());
  uint8_t u[32];
  static const uint8_t UNO[4] = {0, 0, 0, 1};
  Hmac h = base;
  h.metti(sale.data(), sale.size());
  h.metti(UNO, 4);
  h.fine(u);
  memcpy(r, u, 32);
  while (--giri) {
    h = base;
    h.metti(u, 32);
    h.fine(u);
    for (int i = 0; i < 32; i++) r[i] ^= u[i];
  }
}

inline std::string hexDa(const uint8_t* p, size_t n) {
  static const char H[] = "0123456789abcdef";
  std::string s;
  s.reserve(2 * n);
  while (n--) { s += H[*p >> 4]; s += H[*p++ & 15]; }
  return s;
}
inline bool hexA(const std::string& s, std::string& out) {
  if (s.size() & 1) return false;
  out.clear();
  auto v = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
  for (size_t i = 0; i < s.size(); i += 2) {
    int a = v(s[i]), b = v(s[i + 1]);
    if (a < 0 || b < 0) return false;
    out += (char)(a << 4 | b);
  }
  return true;
}
// Confronto che dura sempre uguale: dal tempo non si capisce quanti caratteri sono giusti
inline bool ugualeFisso(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  uint8_t d = 0;
  for (size_t i = 0; i < a.size(); i++) d |= (uint8_t)a[i] ^ (uint8_t)b[i];
  return !d;
}

inline void sigilloFlusso(const uint8_t* k, const std::string& iv, std::string& d) {
  uint8_t e[32], b[32];
  hmac(k, "cifra", e);
  for (size_t i = 0; i < d.size(); i++) {
    if (!(i & 31)) {
      uint32_t n = i / 32;
      hmac(e, iv + std::string({(char)(n >> 24), (char)(n >> 16), (char)(n >> 8), (char)n}), b);
    }
    d[i] ^= b[i & 31];
  }
}
inline std::string sigilloFirma(const uint8_t* k, const std::string& ctx, const std::string& dati) {
  uint8_t m[32], t[32];
  hmac(k, "firma", m);
  hmac(m, ctx + '\0' + dati, t);
  return hexDa(t, 32);
}
inline std::string sigilla(const uint8_t* k, const std::string& ctx, std::string testo, const uint8_t* iv16) {
  std::string iv((const char*)iv16, 16);
  sigilloFlusso(k, iv, testo);
  testo = iv + testo;
  return hexDa((const uint8_t*)testo.data(), testo.size()) + sigilloFirma(k, ctx, testo);
}
inline bool dissigilla(const uint8_t* k, const std::string& ctx, const std::string& s, std::string& testo) {
  std::string d;
  if (s.size() < 96 || !hexA(s.substr(0, s.size() - 64), d)) return false;
  if (!ugualeFisso(sigilloFirma(k, ctx, d), s.substr(s.size() - 64))) return false;
  testo = d.substr(16);
  sigilloFlusso(k, d.substr(0, 16), testo);
  return true;
}
