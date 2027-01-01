# Changes vs upstream xiaozhi-esp32 (`aef367f`)

All changes live in `main/` (no managed/vendor component was modified) and add
the ESPVOCAT experience on the ESP-VoCat board:

## New config

- `CONFIG_SERVER_WAKE_WORD` (Kconfig.projbuild, default `n`, enabled in
  `sdkconfig` for ESP-VoCat): disables WakeNet, keeps the microphone uplink
  active while idle, opens the WebSocket on demand and advertises
  `features.server_wake` in `hello`.
- `espvocat_lang.h`: firmware string table for PT/EN/ES/ZH (toasts, status,
  network, language names) + NVS persistence (`espvocat/language`).

## `main/application.*`

- `StartServerWakeIdle()`: idle mode with VP enabled, WakeNet off, retries
  channel reopen every 5 s. Idle (and every turn end) keeps the WiFi in
  `LOW_POWER` (`WIFI_PS_MAX_MODEM`); `speaking`/connect use `PERFORMANCE`.
- Wake word is the primary interaction: the microphone is never muted. A touch
  in idle only re-ensures the uplink and sends `listen detect "toque"` (opens
  the conversation window on the bridge); the end of a reply (`tts stop`) goes
  back to `idle` (server-wake listening) instead of staying in `listening`;
  server `goodbye` just returns to `idle` and the bridge's close is re-opened
  by the 5 s retry.
- Language sync: device sends its current language on channel open, handles
  `{"type":"language","code":...}` (updates NVS/UI + toast), exposes
  `SendLanguage()`.
- `SendBargeState(bool)` / protocol `barge` message (pause barge-in during
  volume drag).

## `main/protocols/protocol.*`

- `SendLanguage(code)` and `SendBargeState(enabled)` JSON messages.
- `features.server_wake` in `AddClientCapabilities`.

## `main/display/emote_display.*` + `display/display.h`

- Hook in the emote flush callback rendering, in RGB565 directly into the
  panel buffer (no assets/fonts):
  - **battery ring** (8 segments, 2 px wide at 175 px radius, antialiased
    with rounded caps, colors by state),
  - **volume slider** capsule (turquoise fill, white knob, 5 dots logic),
  - **full-screen menu** drawn with primitives: main page (Back, Settings,
    Brightness, Status, Network, Firmware), Settings page (Back, Wi-Fi,
    Language), Language page (Back + BR/US/ES/CN flags, current outlined),
    and a QR overlay page (back button only).
  - renderer primitive helpers (rounded rect, disc, line, triangle, arc,
    capsule, border).
- New Display virtuals: `SetVolumeSlider`, `SetBatteryRing`, `SetMenuState`,
  `SetMenuLanguage`, `ShowWifiQr`, `HideWifiQr` (EmoteDisplay overrides).
- Battery ring animation timer (10 Hz refresh while charging) and QR display
  using `emote_set_qrcode_data`.

## `main/boards/espressif/esp-vocat/esp_vocat.cc`

- Gesture engine in `touch_event_task`: 320 ms double-tap window, single-tap
  action deferred to distinguish double tap, menu pages/state, per-icon
  actions (brightness cycle, status/network/version toasts, language
  selection, Wi-Fi provisioning with QR task), AP exit via Back/double-tap.
- Touch actions: `WakeScreenIfSleeping(bool announce)`, volume drag loop
  polling CST816S every 25 ms, barge pause message, language selection +
  persistence + `SendLanguage`.
- Board constructor loads language from NVS; menu prevents screen sleep.
- `esp_vocat_lang.h` lookup used for localized toasts.
- Battery gauge (BQ27220) diagnostics every 30 s (`BATT soc=… v=… i=… rm/fcc/dc
  cyc soh st op`) and extra fields in `get_device_status` (`voltage_mv`,
  `current_ma`, `avg_current_ma`, `remaining_mah`, `full_charge_mah`,
  `design_mah`, `cycles`, `soh`, `status_flags`, `op_status`).
- Menu **Status** icon (battery) also resyncs the gauge: `OCV_CMD` (`Control()`
  0x000C), waits for the measurement, re-reads and refreshes the ring/toast.

## `main/boards/espressif/esp-vocat/config.json`

- Adds `CONFIG_SERVER_WAKE_WORD=y` to the board defaults.
