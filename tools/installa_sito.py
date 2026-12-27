#!/usr/bin/env python3
# Costruisce il sito "Installa dal browser" (GitHub Pages) con i firmware appena compilati.
#
#   pio run -e camera -e camera_s3 && python3 tools/installa_sito.py <cartella del sito>
#
# Lo usa .github/workflows/installa.yml. Si può provare sul PC: python3 -m http.server -d <cartella del sito>
# (Web Serial funziona su http://localhost). Le parti sono separate, non il factory unico: così chi non cancella la
# scheda tiene le impostazioni (NVS a 0x9000).
import json, os, re, shutil, sys

RADICE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CORE = os.environ.get("PLATFORMIO_CORE_DIR") or os.path.expanduser("~/.platformio")
APP0 = os.path.join(CORE, "packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin")
# ambiente, chip per ESP Web Tools, indirizzo del bootloader
SCHEDE = [("camera", "ESP32", 0x1000), ("camera_s3", "ESP32-S3", 0x0)]

if len(sys.argv) != 2:
    sys.exit("uso: installa_sito.py <cartella del sito>")
out = sys.argv[1]
ver = re.search(r'ENH_VERSIONE "([^"]+)"', open(f"{RADICE}/lib/comune/versione.h", encoding="utf-8").read())[1]
man = {"name": "NoRouterCam", "version": ver, "new_install_prompt_erase": True, "new_install_improv_wait_time": 0, "builds": []}
for env, chip, boot in SCHEDE:
    build, dest = f"{RADICE}/.pio/build/{env}", f"{out}/firmware/{env}"
    os.makedirs(dest, exist_ok=True)
    parti = []
    for f, o in ((f"{build}/bootloader.bin", boot), (f"{build}/partitions.bin", 0x8000), (APP0, 0xE000), (f"{build}/firmware.bin", 0x10000)):
        shutil.copy(f, dest)
        parti.append({"path": f"firmware/{env}/{os.path.basename(f)}", "offset": o})
    # le stesse parti, agli stessi indirizzi, del factory fatto da PlatformIO
    fab = open(f"{build}/firmware.factory.bin", "rb").read()
    for p in parti:
        b = open(f"{out}/{p['path']}", "rb").read()
        if fab[p["offset"] + 64:p["offset"] + len(b) - 64] != b[64:-64]:
            sys.exit(f"{env}: {p['path']} non corrisponde al factory a {p['offset']:#x}")
    man["builds"].append({"chipFamily": chip, "parts": parti})
json.dump(man, open(f"{out}/manifest.json", "w"), indent=1)
html = open(f"{RADICE}/installa/index.html", encoding="utf-8").read().replace("@VERSIONE@", ver)
open(f"{out}/index.html", "w", encoding="utf-8").write(html)
shutil.copy(f"{RADICE}/installa/favicon.svg", out)
print(f"Sito {ver} pronto in {out}")
