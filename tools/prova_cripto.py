# Prova di lib/comune/cripto.h sul PC, contro hashlib/hmac di Python.  Uso: python3 tools/prova_cripto.py  (serve g++)
import hashlib, hmac as H, os, random, subprocess, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CPP = r'''#include "cripto.h"
#include <iostream>
int main(){std::string op,a,b,c,d;while(std::cin>>op>>a>>b>>c>>d){auto u=[](std::string s){std::string o;hexA(s.substr(1),o);return o;};
 std::string A=u(a),B=u(b),C=u(c),D=u(d);uint8_t r[32];const uint8_t*k=(const uint8_t*)A.data();
 if(op=="sha"){Sha256 s;s.metti(A.data(),A.size());s.fine(r);std::cout<<hexDa(r,32);}
 if(op=="hmac"){hmac(k,B,r);std::cout<<hexDa(r,32);}
 if(op=="kdf"){pbkdf2(A,B,50000,r);std::cout<<hexDa(r,32);}
 if(op=="sig")std::cout<<sigilla(k,B,C,(const uint8_t*)D.data());
 if(op=="apri"){std::string t;std::cout<<(dissigilla(k,B,C,t)?"x"+hexDa((const uint8_t*)t.data(),t.size()):"NO");}
 std::cout<<std::endl;}}'''


def h(k, m): return H.new(k, m, hashlib.sha256).digest()
def flusso(k, iv, d):
    e = h(k, b"cifra")
    s = b"".join(h(e, iv + i.to_bytes(4, "big")) for i in range(len(d) // 32 + 1))
    return bytes(x ^ y for x, y in zip(d, s))
def sigilla(k, ctx, t, iv):
    c = iv + flusso(k, iv, t)
    return (c + h(h(k, b"firma"), ctx + b"\0" + c)).hex()
def apri(k, ctx, s):
    b = bytes.fromhex(s); c, t = b[:-32], b[-32:]
    return flusso(k, c[:16], c[16:]) if H.compare_digest(h(h(k, b"firma"), ctx + b"\0" + c), t) else None


def main():
    R = random.Random(1); rb = R.randbytes
    righe, attesi = [], []
    def p(op, *a, atteso):
        a = list(a) + [b""] * (4 - len(a))
        righe.append(op + " " + " ".join("x" + x.hex() for x in a)); attesi.append(atteso)
    for n in list(range(0, 200)) + [1000, 5000]:
        m = rb(n); p("sha", m, atteso=hashlib.sha256(m).hexdigest())
        k = rb(32); p("hmac", k, m, atteso=h(k, m).hex())
        iv = rb(16); s = sigilla(k, b"ciao|1", m, iv)
        p("sig", k, b"ciao|1", m, iv, atteso=s)
        p("apri", k, b"ciao|1", s.encode(), atteso="x" + m.hex())
        p("apri", k, b"ciao|2", s.encode(), atteso="NO")                       # altro contesto
        i = R.randrange(len(s)); g = s[:i] + ("0" if s[i] != "0" else "1") + s[i + 1:]
        p("apri", k, b"ciao|1", g.encode(), atteso="NO")                       # una cifra cambiata
        p("apri", rb(32), b"ciao|1", s.encode(), atteso="NO")                  # altra chiave
        p("apri", k, b"ciao|1", s[:-2].encode(), atteso="NO")                  # troncato
    for pw in [b"a", b"correct horse", "perché no".encode(), rb(100)]:
        p("kdf", pw, b"telecamere|Casa", atteso=hashlib.pbkdf2_hmac("sha256", pw, b"telecamere|Casa", 50000).hex())
    with tempfile.TemporaryDirectory() as d:
        open(d + "/t.cpp", "w").write(CPP)
        subprocess.run(["g++", "-std=c++17", "-O2", "-Wall", "-fsanitize=address,undefined", "-I", ROOT + "/lib/comune", d + "/t.cpp", "-o", d + "/t"], check=True)
        o = subprocess.run([d + "/t"], input="\n".join(righe) + "\n", capture_output=True, text=True)
    out = o.stdout.split("\n")[:-1]
    sbagliate = [r[:60] for r, a, b in zip(righe, attesi, out) if a != b]
    assert len(out) == len(attesi) and not sbagliate and not o.stderr, (len(out), len(attesi), sbagliate[:3], o.stderr[:500])
    print(f"cripto.h: {len(out)} prove riuscite")


if __name__ == "__main__":
    main()
