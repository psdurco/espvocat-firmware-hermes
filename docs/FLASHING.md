# Flashing guide (Windows / Linux)

## What you need

- ESP-VoCat board + USB-C data cable (the board exposes a USB-Serial/JTAG port:
  Linux `/dev/ttyACM0`, Windows `COMx`).
- Python 3 + `esptool` (`pip install esptool==5.*` / `pipx install esptool`).
  Tip: if you also cloned the bridge repo, its `.venv/bin/python -m esptool`
  already works.
- Release assets (auto-downloaded by `scripts/flash.sh`):
  `bootloader.bin`, `partition-table.bin`, `ota_data_initial.bin`,
  `xiaozhi.bin`, `configured_assets.bin`.

## Linux — one command

```bash
cd espvocat-firmware-hermes
./scripts/flash.sh                  # default port /dev/ttyACM0, keeps Wi-Fi/NVS
./scripts/flash.sh /dev/ttyACM0 --full   # erases everything (Wi-Fi setup AP next boot)
```

Manual equivalent:

```bash
python3 -m esptool --chip esp32s3 -p /dev/ttyACM0 -b 921600 \
  --before default-reset --after hard-reset write-flash \
  --flash-mode dio --flash-freq 80m --flash-size 16MB \
  0x0 bootloader.bin 0x8000 partition-table.bin 0xd000 ota_data_initial.bin \
  0x20000 xiaozhi.bin 0x800000 configured_assets.bin
```

Linux permissions: add your user to the serial group
(`sudo usermod -aG dialout $USER`, log out/in) or run with `sudo`.

## Windows — esptool

1. Download the five `.bin` files from the latest GitHub Release into one folder.
2. Open PowerShell in that folder (Python and `pip install esptool` done):
   find your port in Device Manager (USB-Serial/JTAG → e.g. `COM5`).
3. Run:

```powershell
python -m esptool --chip esp32s3 -p COM5 -b 921600 --before default-reset --after hard-reset `
  write-flash --flash-mode dio --flash-freq 80m --flash-size 16MB `
  0x0 bootloader.bin 0x8000 partition-table.bin 0xd000 ota_data_initial.bin `
  0x20000 xiaozhi.bin 0x800000 configured_assets.bin
```

## Windows — Espressif Flash Download Tool (GUI)

1. Open `flash_download_tool`, choose **ESP32-S3**, USB download mode.
2. Add the five files with offsets:
   `bootloader.bin @ 0x0`, `partition-table.bin @ 0x8000`,
   `ota_data_initial.bin @ 0xd000`, `xiaozhi.bin @ 0x20000`,
   `configured_assets.bin @ 0x800000`.
3. SPI settings: DIO, 80 MHz, 16 MB. Select your COM port, BAUD 921600, START.
4. To wipe Wi-Fi/NVS, tick Erase Flash (or run `flash.sh --full` on Linux).

## If flashing fails

- "Failed to connect": hold **BOOT**, tap **RST**, release **BOOT**, then run
  the flash command again (the board's auto-reset may be blocked by the
  serial/JTAG driver).
- Close any serial monitor (`idf.py monitor`, screen, minicom) holding the port.
- "Invalid head of packet": lower the baud to `460800` or `115200`.
- After flashing with `--full`, the device boots into Wi-Fi setup: it opens
  `Xiaozhi-XXXX` and shows a QR code; the portal is `http://192.168.4.1`.

## After first boot

1. Scan the QR (or join `Xiaozhi-XXXX`) → pick your 2.4 GHz Wi-Fi → optionally
   set **Custom OTA URL** to `http://<pc-ip>:8003/xiaozhi/ota/`.
2. The device reboots into idle: two eyes, battery ring around the edge and the
   turquoise volume bar below the eyes.
3. Start the bridge (`espvocat-hermes` repo) and say "Oi Hermes" or tap the
   screen.

To update later without erasing Wi-Fi, re-run `./scripts/flash.sh` (it flashes
the app and assets partitions and keeps NVS/Wi-Fi).
