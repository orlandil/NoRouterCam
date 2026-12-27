# NoRouterCam (ESP32-CAM)

🇬🇧 English · 🇮🇹 [Italiano](README.it.md)

**Turn on a few ESP32-CAMs and they find each other.** The first one creates the WiFi network, the others join. No
router, no server, no app: every preview opens in one page on your phone, and each camera **records to its own microSD**. If the leader goes off, another camera takes over.

> **Status: not yet tested on real hardware.** It builds for both boards; the pages and the cryptography are tested on a PC.

- **Records to microSD:** a photo every minute (adjustable) and, on motion, a burst of 1 or 2 photos per second
- Archive by day and hour, played back like a film from the phone; the oldest photos are deleted when space runs out
- Quiet by default: the pages show one still per camera every 3 to 60 seconds, adjusting to link speed and number of cameras; live view starts only when you ask for it
- Works without internet; home WiFi is optional
- Password-protected pages, sealed messages between cameras
- Pages in English and Italian, 3D-printable cases in `case/`

## First start

1. **[Install the firmware from the browser](https://orlandil.github.io/NoRouterCam/)** with a USB cable (Chrome or Edge on a
   computer), or build it yourself (see [Boards](#boards)). Then power the board on.
2. Join the WiFi network **Camera-Setup-XXXX** (password `camera-setup`). The page opens by itself, otherwise open
   http://192.168.5.1
3. Choose **It is the first camera** and enter:
   - the **network name**;
   - the **WiFi password** of the cameras' network;
   - the **access password**, needed to see the pictures and change the settings.
4. For every other camera, with the first one on, choose **Add it to the others** and enter the same three values. The
   camera checks them right away and tells you which one is wrong.

Then join the cameras' network and open http://192.168.4.1. The page also has a label to print, with a QR code for the network.

Until it is set up, a camera takes no pictures and shows nothing.

## Recording to microSD

Put a FAT32 microSD in each camera: every camera records on its own, even with no phone connected and no internet.

- **Periodic photos**, one a minute by default; you can change the interval or turn them off.
- **Motion:** a burst of 1 or 2 photos per second while something moves. You choose sensitivity, duration and the area to
  watch. It is on from the start; you can turn it off in the camera's settings.
- **Archive** in the camera page: choose day and hour, or a motion event, and play the photos in sequence.
- You choose how many days to keep; otherwise the oldest are deleted when space runs out.

These are sequences of photos, not video files, and there is no sound. Without a microSD you still get previews and live view.

## Home WiFi (optional)

In the page with all the cameras: **⚙** → choose the network. The cameras then get the time from the internet and open at
http://noroutercam.local from any device at home. If the home WiFi goes off, they return to their own network.

## Security

| What | How |
|---|---|
| Cameras' network | WPA2, password chosen by you. There is no default |
| Pictures, archive, settings | Access password. It never travels over the network: the browser proves it knows it (PBKDF2 + HMAC, single-use number) |
| After login | A token valid for 30 days; changing the password cancels all of them |
| Wrong passwords | After 5 in a row the address has to wait, from 30 seconds up to 15 minutes |
| Firmware update, factory reset, home WiFi, password change | The access password is asked again |
| Messages between cameras, home WiFi password, new passwords | Encrypted and signed; they cannot be replayed |

What it does **not** protect against:

- **There is no HTTPS.** Someone who is already inside the network and intercepts the traffic can see the pictures and
  copy the token of whoever is logged in. Do not expose the cameras to the internet: to reach them from outside use a VPN.
- **First start.** The setup network uses a known password. Set the cameras up with nobody untrusted within WiFi range.
- **Physical access.** Photos on the microSD and the keys in the flash are not encrypted. Pressing RST 5 times resets the
  camera, and whoever sets it up again can see the photos on its microSD.
- **Weak passwords.** Recorded traffic can be used to try passwords offline: three or four random words are a good choice.
- **Firmware files are not signed.** Only install the ones you trust.

To change the passwords: **⚙** → **Passwords**, with all the cameras on. Forgotten password: press RST 5 times (about one
every 2 seconds) on each camera and set it up again.

Respect the privacy of the people you film and the law of your country.

## Limits

- About **8 cameras and 2 phones** at the same time on the cameras' own network.
- Every camera must be within range of the leader (or of the router, on the home network).
- One live view at a time per camera.
- Without internet the time comes from the first phone that opens the page. Until then the photos have a provisional
  time, and are corrected afterwards.

## Boards

| Board | Environment | First upload |
|---|---|---|
| ESP32-CAM AI-Thinker (with PSRAM) | `camera` | ESP32-CAM-MB base: `pio run -e camera -t upload` |
| ESP32-S3-CAM N16R8 | `camera_s3` | "COM" USB port: `pio run -e camera_s3 -t upload` |

Later updates: camera page → Settings → General → Update, with `.pio/build/<environment>/firmware.bin`.

## Tests

```
python3 tools/prova_cripto.py     # cryptography, against Python's own (needs g++)
python3 tools/prova_pagine.py     # the real pages in Chromium, with two simulated cameras
```

## Origin

Born from the camera firmware of ESP-NOW Home, by the same author. NoRouterCam uses plain WiFi, not ESP-NOW.

## License

MIT. Part of the cases is CC BY 4.0, adapted from le_zap: see [case/ESP32-Cam tripod](case/ESP32-Cam%20tripod/README.md).
