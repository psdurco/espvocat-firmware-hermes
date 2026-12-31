# Building from source

## Toolchain

- **ESP-IDF v6.1.x** (this fork is at upstream branch working point `aef367f`;
  v5.x is not supported). Install per the official Espressif guide, e.g.:

  ```bash
  git clone -b release/v6.1 --recursive https://github.com/espressif/esp-idf.git ~/esp-idf
  ~/esp-idf/install.sh esp32s3
  . ~/esp-idf/export.sh
  ```

- Python 3.10+ inside the ESP-IDF environment, `cmake`, `ninja`.
- Managed components are resolved from `main/idf_component.yml` +
  `dependencies.lock` on the first build (network required). They are not
  committed to git.

## Configure and build

```bash
cd espvocat-firmware-hermes
. ~/esp-idf/export.sh
idf.py set-target esp32s3
idf.py menuconfig      # optional: Xiaozhi Assistant -> OTA URL -> your PC
idf.py build
```

Key `sdkconfig` values (already committed):

| Symbol | Value |
|---|---|
| `CONFIG_IDF_TARGET` | `esp32s3` |
| `CONFIG_BOARD_TYPE_ESP_VOCAT` | `y` |
| `CONFIG_SERVER_WAKE_WORD` | `y` (server-side wake word; WakeNet disabled) |
| `CONFIG_USE_DEVICE_AEC` | `y` (hardware AEC for full-duplex barge-in) |
| `CONFIG_SR_WN_WN9_HIESP` | `y` (compiled but disabled at runtime) |
| `CONFIG_LANGUAGE_PT_BR` | `y` (base system locale) |
| `CONFIG_FLASHMODE_DIO`, `CONFIG_ESPTOOLPY_FLASHSIZE_16MB` | 16 MB DIO 80 MHz |
| `CONFIG_OTA_URL` | **change to** `http://<your-pc-ip>:8003/xiaozhi/ota/` |

Output artifacts:

- `build/bootloader/bootloader.bin` → flash at `0x0`
- `build/partition_table/partition-table.bin` → `0x8000`
- `build/ota_data_initial.bin` → `0xd000`
- `build/xiaozhi.bin` → `0x20000`
- `build/configured_assets.bin` → `0x800000`

Flash them with `./scripts/flash.sh /dev/ttyACM0 --local` (preserves NVS).

## Keeping the OTA URL flexible

The OTA URL is read in this order: NVS `wifi/ota_url` (set through the device
web portal's **Custom OTA URL** field) → `CONFIG_OTA_URL`. So a prebuilt image
can be pointed at any PC without rebuilding: open the device setup AP, set
Custom OTA URL, save.

## Common issues

- **`managed_components` download fails** — check network/proxy access to
  `components-file.espressif.com` and `components.espressif.com`; delete
  `dependencies.lock` and rebuild only if you accept upgraded component
  versions.
- **Flash size mismatch errors** — make sure `CONFIG_ESPTOOLPY_FLASHSIZE_16MB`
  is kept (ESP-VoCat has 16 MB flash and a custom `partitions/v2/16m.csv`).
- **Tag/version warnings about OTA URL / AEC defaults** during build are
  harmless (the committed `sdkconfig` overrides the Kconfig defaults).
- **No wake word after flashing** — expected: WakeNet is disabled by
  `CONFIG_SERVER_WAKE_WORD`; wake word is detected on the bridge
  ("Oi Hermes"). Use touch or say "Oi Hermes" within earshot of the device.

See upstream [docs/](docs/) for the rest of the xiaozhi documentation.
