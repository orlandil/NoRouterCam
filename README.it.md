# NoRouterCam (ESP32-CAM)

🇬🇧 [English](README.md) · 🇮🇹 Italiano

**Accendi qualche ESP32-CAM e si trovano da sole.** La prima crea la rete WiFi, le altre entrano. Senza router, server o
app: tutte le anteprime si aprono in una pagina sul telefono, e ogni telecamera **registra sulla sua microSD**. Se il capo si spegne, un'altra prende il suo posto.

> **Stato: non ancora provato su schede vere.** Si compila per tutte e due le schede; pagine e crittografia sono provate sul PC.

## Prima accensione

1. **[Installa il firmware dal browser](https://orlandil.github.io/NoRouterCam/)** con un cavo USB (Chrome o Edge su un
   computer), oppure compilalo (vedi [Schede](#schede)). Poi accendi.
2. Entra nella rete WiFi **Camera-Setup-XXXX** (password `camera-setup`). La pagina si apre da sola, altrimenti apri
   http://192.168.5.1
3. Scegli **È la prima telecamera** e scrivi:
   - il **nome della rete**;
   - la **password della rete WiFi** delle telecamere;
   - la **password d'accesso**, che serve per vedere le immagini e cambiare le impostazioni.
4. Per ogni altra telecamera, con la prima accesa, scegli **Aggiungila alle altre** e scrivi gli stessi tre dati. La
   telecamera li controlla subito e dice quale è sbagliato.

Poi entra nella rete delle telecamere e apri http://192.168.4.1. Da lì si stampa anche l'etichetta con il QR della rete.

Finché non è configurata, una telecamera non fotografa e non fa vedere niente.

## Registrazione su microSD

Metti una microSD FAT32 in ogni telecamera: ognuna registra per conto suo, anche senza telefoni collegati e senza internet.

- **Foto periodiche**, una al minuto se non cambi niente; puoi cambiare l'intervallo o spegnerle.
- **Movimento:** una raffica di 1 o 2 foto al secondo finché qualcosa si muove. Scegli sensibilità, durata e zona da
  controllare. È acceso da subito; si spegne dalle impostazioni della telecamera.
- **Archivio** nella pagina della telecamera: scegli giorno e ora, o un movimento, e riproduci le foto in sequenza.
- Scegli quanti giorni tenere; altrimenti le più vecchie si cancellano quando finisce lo spazio.

Le pagine mostrano un fotogramma per telecamera ogni 3-60 secondi, regolandosi da sole sulla velocità del collegamento e sul numero di telecamere; la diretta parte solo quando la chiedi.

Sono sequenze di foto, non file video, e non c'è l'audio. Senza microSD restano anteprime e diretta.

## Rete WiFi di casa (facoltativa)

Nella pagina con tutte le telecamere: **⚙** → scegli la rete. Le telecamere prendono l'ora da internet e si aprono da ogni
dispositivo di casa su http://noroutercam.local. Se il WiFi di casa si spegne, tornano alla loro rete.

## Sicurezza

| Che cosa | Come |
|---|---|
| Rete delle telecamere | WPA2, con la password scelta da te. Non ce n'è una predefinita |
| Immagini, archivio, impostazioni | Password d'accesso. Non passa mai in rete: il browser dimostra di conoscerla (PBKDF2 + HMAC, numero usa e getta) |
| Dopo l'accesso | Un gettone valido 30 giorni; cambiando password non vale più nessuno |
| Password sbagliate | Dopo 5 di fila quell'indirizzo deve aspettare, da 30 secondi a 15 minuti |
| Aggiornamento, impostazioni di fabbrica, WiFi di casa, cambio password | La password d'accesso si richiede |
| Messaggi tra telecamere, password del WiFi di casa, password nuove | Cifrati e firmati; non si possono ripetere |

Da che cosa **non** protegge:

- **Non c'è HTTPS.** Chi è già dentro la rete e intercetta il traffico può vedere le immagini e copiare il gettone di chi è
  entrato. Non esporre le telecamere su internet: per vederle da fuori usa una VPN.
- **Prima accensione.** La rete di configurazione ha una password nota. Configura le telecamere senza estranei a portata
  di WiFi.
- **Accesso fisico.** Le foto sulla microSD e le chiavi nella memoria non sono cifrate. Premendo RST 5 volte la telecamera
  si azzera, e chi la riconfigura vede le foto della sua microSD.
- **Password deboli.** Con il traffico registrato si possono provare password a tavolino: vanno bene tre o quattro parole a caso.
- **I file del firmware non sono firmati.** Installa solo quelli di cui ti fidi.

Per cambiare le password: **⚙** → **Password**, con tutte le telecamere accese. Password dimenticata: premi RST 5 volte (una
ogni 2 secondi circa) su ogni telecamera e riconfigurala.

Rispetta la privacy di chi riprendi e le leggi del tuo paese.

## Limiti

- Circa **8 telecamere e 2 telefoni** insieme sulla rete delle telecamere.
- Ogni telecamera deve essere a portata del capo (o del router, sulla rete di casa).
- Una diretta alla volta per telecamera.
- Senza internet l'ora la dà il primo telefono che apre la pagina. Fino ad allora le foto hanno un'ora provvisoria, che poi
  si corregge.

## Schede

| Scheda | Ambiente | Primo caricamento |
|---|---|---|
| ESP32-CAM AI-Thinker (con PSRAM) | `camera` | basetta ESP32-CAM-MB: `pio run -e camera -t upload` |
| ESP32-S3-CAM N16R8 | `camera_s3` | presa USB "COM": `pio run -e camera_s3 -t upload` |

Aggiornamenti successivi: pagina della telecamera → Impostazioni → Generali → Aggiornamento, con
`.pio/build/<ambiente>/firmware.bin`.

## Prove

```
python3 tools/prova_cripto.py     # crittografia, contro quella di Python (serve g++)
python3 tools/prova_pagine.py     # le pagine vere in Chromium, con due telecamere simulate
```

## Origine

Nato dal firmware della telecamera di ESP-NOW Home, dello stesso autore. NoRouterCam usa il normale WiFi, non ESP-NOW.

## Licenza

MIT. Una parte delle scatole è CC BY 4.0, adattata da le_zap: vedi [case/ESP32-Cam tripod](case/ESP32-Cam%20tripod/README.it.md).
