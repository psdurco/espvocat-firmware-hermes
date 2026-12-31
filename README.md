# ESPVOCAT Firmware (Hermes edition)

Firmware for the **ESP-VoCat** (Espressif ESP32-S3 voice kit, 1.85" 360×360 round
touch LCD, ES7210 dual-mic array + ES8311 speaker, battery gauge) built for the
[espvocat-hermes](https://github.com/psdurco/espvocat-hermes) bridge: a fully
local, wake-word-driven voice assistant that talks to the Hermes agent on your PC.

This is a fork of [78/xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) with the
features below added for the ESP-VoCat board (all overlays are rendered by the
firmware itself — no extra assets or fonts).

![ESP-VoCat running ESPVOCAT firmware](images/espvocat-hero.png)

## What is different from stock xiaozhi-esp32

| Feature | Details |
|---|---|
| **Server-side wake word** (`CONFIG_SERVER_WAKE_WORD`) | WakeNet is disabled; the device keeps its microphone uplink active while idle and the PC bridge detects the wake word with Whisper — **"Oi Hermes"**, "Hi Hermes", "Hola Hermes", "你好 Hermes". Touch also opens a conversation window. No WakeNet model needed, any language works. |
| **Battery ring** | 8 thin segments hugging the edge of the round screen (`ceil(level/12.5%)` segments lit). Green while discharging; red when ≤ 25% (last two segments); all segments pulse light-red while charging on USB; turquoise when fully charged (same color as the volume bar). Fed 1×/s from the battery gauge. |
| **Touch volume slider** | Always-visible bar below the eyes (in the "cat mouth" spot): drag to set 0–100% in 5% steps, applied live to the ES8311 and saved to NVS. While dragging, the firmware tells the bridge to pause voice barge-in so touching the bar never interrupts speech. |
| **Full-screen touch menu** | **Double-tap** while the screen is awake opens a full-screen icon menu (replaces the face; volume bar hidden; battery ring stays). Icons: **Back**, **Settings** (gear), **Brightness** (sun: cycles 20/40/60/80/100% with a 5-dot level indicator), **Status** (battery %, charging state, volume toast), **Network** (SSID, IP, RSSI toast), **Firmware** (firmware + ESP-IDF version toast). |
| **Settings submenu** | **Back**, **Wi-Fi** (starts the setup AP and shows a QR code to join it + portal URL), **Language** (globe → page with flags for pt-BR, en-US, es-ES, zh-CN; the current language is outlined; Back returns to Settings). Double-tap inside the menu = Back. |
| **Wi-Fi provisioning with QR** | Selecting Wi-Fi opens an AP `Xiaozhi-XXXX` (open network) and shows a `WIFI:T:nopass;S:Xiaozhi-XXXX;;` QR code on the screen while hiding the eyes; the captive portal at `192.168.4.1` saves your home network. Tap Back (shown over the QR) or double-tap to leave AP mode. |
| **Touch to talk / hang up** | Single tap toggles conversation (interrupt while speaking; hang up while listening — microphone off until the next tap); a double-tap is recognized through a 320 ms tap window. |
| **Multilingual UI** | Custom toasts (status/network/firmware/"here I am"/sleep warning) and the menu are localized to PT-BR, EN-US, ES-ES, zh-CN (PT-BR is native; Chinese uses English text on screen because the built-in font is Latin, speech is handled by the bridge). Language is stored in NVS (`espvocat/language`) and synchronized with the bridge via `{"type":"language"}` messages. |
| **Goodbye / mic off** | When the bridge closes the session ("tchau"), the firmware turns the microphone off (deaf) until the next touch. |
| **OTA URL override** | `Custom OTA URL` in the device's web portal (NVS `wifi/ota_url`) lets a prebuilt image point at any PC bridge IP without rebuilding. |

The stock xiaozhi features remain: Wi-Fi provisioning portal, OTA checks, MCP
bridge tools, emotion animations from the Emote assets, the boot-button click
handler (toggles conversation) and the power/battery handling.

## Flashing the prebuilt release (recommended)

The [Releases](../../releases) page ships the binaries for the exact source in
this repository:
`bootloader.bin`, `partition-table.bin`, `ota_data_initial.bin`, `xiaozhi.bin`,
`configured_assets.bin` (+ `SHA256SUMS`). No toolchain needed.

**Linux:**

```bash
git clone https://github.com/psdurco/espvocat-firmware-hermes
cd espvocat-firmware-hermes
pip install esptool            # or reuse ../espvocat-hermes/.venv
./scripts/flash.sh /dev/ttyACM0          # preserves Wi-Fi/NVS
./scripts/flash.sh /dev/ttyACM0 --full   # erases flash, starts setup AP on next boot
```

**Windows:** install Python + esptool (`pip install esptool`), connect the
board by USB, then:

```powershell
python -m esptool --chip esp32s3 -p COM5 -b 921600 --before default-reset --after hard-reset `
  write-flash --flash-mode dio --flash-freq 80m --flash-size 16MB `
  0x0 bootloader.bin 0x8000 partition-table.bin 0xd000 ota_data_initial.bin `
  0x20000 xiaozhi.bin 0x800000 configured_assets.bin
```

Or use the Espressif Flash Download Tool (chip ESP32-S3, SPI DIO 80 MHz, 16 MB)
with the same file offsets. See [docs/FLASHING.md](docs/FLASHING.md) for the
step-by-step tutorial and troubleshooting.

After flashing:

1. On first boot (no saved network) the device opens the `Xiaozhi-XXXX` AP and
   shows a QR code. Scan it, open `http://192.168.4.1`, select your 2.4 GHz
   network and optionally fill **Custom OTA URL** with
   `http://<your-pc-ip>:8003/xiaozhi/ota/`.
2. Start the bridge from the companion repository
   **[psdurco/espvocat-hermes](https://github.com/psdurco/espvocat-hermes)**
   (its README has the full paired setup guide).
3. Say **"Oi Hermes"** or tap the screen and talk.

> Prebuilt images embed a placeholder OTA URL (`http://192.168.1.100:8003/...`).
> Point the device at your PC either via the portal's **Custom OTA URL** field
> or by rebuilding with your IP in `CONFIG_OTA_URL`.

## Building from source

Requirements: **ESP-IDF v6.1.1** (per upstream policy v6.0.1+), Python env with
`idf.py`. The project config is in `sdkconfig` (target `esp32s3`, board
`CONFIG_BOARD_TYPE_ESP_VOCAT=y`, `CONFIG_SERVER_WAKE_WORD=y`, 16 MB flash,
custom partition table `partitions/v2/16m.csv`).

```bash
git clone https://github.com/psdurco/espvocat-firmware-hermes
cd espvocat-firmware-hermes
. $IDF_PATH/export.sh           # ESP-IDF 6.1.x environment
idf.py set-target esp32s3
# edit sdkconfig: CONFIG_OTA_URL="http://<your-pc-ip>:8003/xiaozhi/ota/"
idf.py build
./scripts/flash.sh /dev/ttyACM0 --local   # uses build/ artifacts
```

ESP-IDF downloads the managed components pinned in `dependencies.lock`
(`espressif2022__esp_emote_gfx`, `espressif2022__esp_emote_expression`,
`espressif2022__esp_emote_assets`, `78__esp-wifi-connect`, etc.). Details and
troubleshooting are in [docs/BUILD.md](docs/BUILD.md).

## Screens

| Idle (face, battery ring, volume bar) | Main menu |
|---|---|
| ![Idle screen](images/screen-idle.png) | ![Main menu](images/menu-main.png) |

| Settings (Back · Wi-Fi · Language) | Language selection (flags) |
|---|---|
| ![Settings menu](images/menu-settings.png) | ![Language menu](images/menu-languages.png) |

- Battery ring: 8 segments (12.5% each). Discharging → green, ≤25% → red,
  charging → pulsing light red, full → turquoise (same as volume slider).
- Volume slider: drag the bar below the eyes; 5% steps; saved in NVS.
- Menu: double-tap the screen while awake; double-tap again (or the Back icon)
  goes back; Back in the language page returns to Settings.

## Gestures and states

| Gesture | Action |
|---|---|
| "Oi Hermes" / tap screen | Start talking (opens conversation window) |
| Single tap while speaking | Interrupt answer and listen |
| Single tap while listening | Hang up (microphone off until next tap) |
| Double tap (awake screen) | Open menu / Back inside the menu |
| Drag bottom bar | Volume |
| Settings → Wi-Fi | Start AP + QR provisioning; Back or double-tap exits |
| Settings → Language → flag | Switch language (persisted, broadcast to bridge) |
| Boot button click | Same as a single tap |

## Repository layout

```
main/                  firmware sources (xiaozhi-esp32) + ESPVOCAT additions
  espvocat_lang.h      firmware i18n table (PT/EN/ES/ZH strings)
  boards/espressif/esp-vocat/   ESP-VoCat board, menu, gestures, overlays logic
  display/emote_display.*       emote renderer hooks: battery ring, volume bar,
                                menu overlay, Wi-Fi QR
  protocols/protocol.*          SendLanguage / SendBargeState messages
  application.*                 server-wake idle, language sync, goodbye/mute
sdkconfig              project configuration (set CONFIG_OTA_URL to your PC)
partitions/, docs/, scripts/   upstream files + flash/build helpers
scripts/flash.sh       one-command flasher (downloads latest release assets)
docs/                  BUILD.md, FLASHING.md, MODIFICATIONS.md
images/                screenshots used in this README
```

## Pairing with the bridge

The bridge repository **[psdurco/espvocat-hermes](https://github.com/psdurco/espvocat-hermes)**
contains the PC side: whisper.cpp STT, Hermes agent, XTTS-v2/Kokoro/Piper TTS,
server-side wake word, VAD/barge-in, social replies, fillers and multilingual
packs. Both READMEs describe the complete flow (flash → bridge → provisioning →
talk).

## License

Firmware code is MIT (upstream xiaozhi-esp32 license, see [LICENSE](LICENSE));
managed Espressif components keep their own licenses (Apache-2.0, etc.).
