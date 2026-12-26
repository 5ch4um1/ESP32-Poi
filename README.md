# ESP32-Poi

A collection of ESP32-C3 firmwares for [Open Pixel Poi](https://openpixelpoi.com)
boards and DIY flow props (WS2812/WS2813 strips). Each variant lives in its own
folder with its own README; they share the same hardware and the same web
control app.

| Folder | Link type | Description |
|---|---|---|
| [`poi_firmware/`](poi_firmware/README.md) | **BLE** | Main firmware: POV pattern playback (3 banks × 5 slots in LittleFS), 4 onboard animations, low-latency BLE streaming |
| [`poi_mirror_poi/`](poi_mirror_poi/README.md) | **Wi-Fi** | Wi-Fi firmware: 14 local animations + Mirror/Live modes, HTTP API, WebSocket + UDP pixel streaming, embedded control page |
| [`webapp/`](webapp/README.md) | — | Web control apps: `oppcontrol.html` (BLE) and `wifi-control.html` (Wi-Fi poi) |
| *esp-now* *(planned)* | **ESP-NOW** | Connectionless broadcast streaming |

The integration plan and progress log are kept outside the repo, in the
`~/poifirmwares` workspace (`project.md`).

## Hardware

* ESP32-C3 Open Pixel Poi board (or compatible)
* 20 × WS2812/WS2813 LED strip
* LiPo battery + soft-power regulator (GPIO 20)
* Single button (GPIO 3)

## Quick start

Requires [ESP-IDF v6.1](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32c3/get-started/index.html):

```bash
cd poi_firmware
idf.py build
idf.py -p [PORT] flash monitor
```

For the control app, serve `webapp/oppcontrol.html` over HTTPS and open it in
Chrome/Edge (Web Bluetooth; iOS Safari is not supported).

## Online flasher & control apps

* **Web flasher**: you can flash all firmwares here in the webflasher:
  <https://5ch4um1.es/esp-flash/> (Chrome/Edge over HTTPS with USB serial).
  Pick the **firmware version** (BLE or poi-mirror-poi/Wi-Fi) and the
  **hardware variant** (20 px / 25 px WS2812 or 55 px APA102).
  ⚠️ **Warning:** a wrong firmware/variant combination will not work with
  your poi.
* **BLE control app**: <https://5ch4um1.es/oppcontrol.html> (same app as
  `webapp/oppcontrol.html`).
* **Wi-Fi control page**: served by the poi itself at `http://<poi-ip>/`;
  hosted copy: <https://5ch4um1.es/wifi-control.html> (same app as
  `webapp/wifi-control.html`, plus **Find pois** discovery — it lists every
  poi on your Wi-Fi automatically, no IP typing needed).
* **Poi Mirror app** (modified copy with Wi-Fi-poi strike/colour support):
  <https://5ch4um1.es/poi-mirror.html> — original app by Nick Woolsey:
  <https://playpoi.com/poi-mirror/>.

## Original-project compatibility

The BLE firmware speaks the original Open Pixel Poi BLE protocol (comm codes,
response framing, FW version 2, pattern format), so the original mobile apps
keep working, while adding streaming/shuffle extensions for our own apps.

## Tests

`tests/` holds the automated test harnesses used during development — the
Wi-Fi firmware suite, BLE protocol/compatibility tests, camera colour
verification and a headless UI smoke test. See
[`tests/tests.md`](tests/tests.md) for how to run them; note that the
camera/visual tests need a vision-capable agent (or a human) to verify the
captured frames.

## License

See [LICENSE](LICENSE).