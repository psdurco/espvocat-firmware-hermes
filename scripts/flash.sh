#!/usr/bin/env bash
# Flashes an ESP-VoCat (ESP32-S3, 16 MB) over USB with the prebuilt ESPVOCAT firmware.
# Downloads the release assets on first run (cached in .fw/).
#
#   ./scripts/flash.sh [PORT] [--full] [--local]
#
#   PORT      serial port (default: /dev/ttyACM0 on Linux; on Windows use COMx)
#   --full    erase flash first (wipes Wi-Fi/NVS; the device will start the setup AP)
#   --local   flash binaries from build/ (source build) and skip the download
#
# Requirements: python3 + esptool (`pip install esptool`, or use the bridge repo's .venv).
set -euo pipefail
cd "$(dirname "$0")/.."

REPO="${FIRMWARE_REPO:-psdurco/espvocat-firmware-hermes}"
URL_BASE="https://github.com/${REPO}/releases/latest/download"
PORT="/dev/ttyACM0"
FULL=0
LOCAL=0
for arg in "$@"; do
  case "$arg" in
    --full) FULL=1 ;;
    --local) LOCAL=1 ;;
    *) PORT="$arg" ;;
  esac
done

FILES=(bootloader.bin partition-table.bin ota_data_initial.bin xiaozhi.bin configured_assets.bin)
SRC=(
  "build/bootloader/bootloader.bin"
  "build/partition_table/partition-table.bin"
  "build/ota_data_initial.bin"
  "build/xiaozhi.bin"
  "build/configured_assets.bin"
)

DST=".fw"
mkdir -p "$DST"
for i in "${!FILES[@]}"; do
  f="${FILES[$i]}"
  if [[ $LOCAL == 1 ]]; then
    [[ -f "${SRC[$i]}" ]] || { echo "missing ${SRC[$i]} — build the firmware first"; exit 1; }
    cp "${SRC[$i]}" "$DST/$f"
  elif [[ ! -s "$DST/$f" ]]; then
    echo "downloading $f ..."
    curl -fL --retry 3 -o "$DST/$f.part" "$URL_BASE/$f"
    mv "$DST/$f.part" "$DST/$f"
  fi
done

ESPTOOL=(python3 -m esptool)
if ! "${ESPTOOL[@]}" version >/dev/null 2>&1; then
  if [[ -x .venv/bin/python ]]; then
    ESPTOOL=(.venv/bin/python -m esptool)
  else
    echo "esptool not found. Install it with: pip install esptool"
    exit 1
  fi
fi

if [[ $FULL == 1 ]]; then
  echo "Erasing flash on $PORT (Wi-Fi credentials will be lost) ..."
  "${ESPTOOL[@]}" --chip esp32s3 -p "$PORT" erase_flash
fi

echo "Flashing ESPVOCAT firmware to $PORT (NVS/Wi-Fi preserved) ..."
"${ESPTOOL[@]}" --chip esp32s3 -p "$PORT" -b 921600 \
  --before default-reset --after hard-reset write-flash \
  --flash-mode dio --flash-freq 80m --flash-size 16MB \
  0x0      "$DST/bootloader.bin" \
  0x8000   "$DST/partition-table.bin" \
  0xd000   "$DST/ota_data_initial.bin" \
  0x20000  "$DST/xiaozhi.bin" \
  0x800000 "$DST/configured_assets.bin"

echo "Done. If auto-reset fails: hold BOOT, tap RST, release BOOT and run again."
