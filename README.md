# ESP32-Poi

A collection of ESP32-C3 firmwares for [Open Pixel Poi](https://openpixelpoi.com)
boards and DIY flow props (WS2812/WS2813 and APA102/SK9822 strips). Each
firmware lives in its own folder with its own README. All firmwares target
the same poi hardware (standard 20 px build; 25 px and 55 px APA102 variants
via compile-time options), but each link type has its **own control app**:
BLE → `oppcontrol.html` (Web Bluetooth), Wi-Fi → the page embedded in the
poi plus `wifi-control.html`.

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
* LED strip: 20 × WS2812/WS2813 (standard), 25 × WS2812, or 55 × APA102/SK9822
* LED data on GPIO 6 (APA102 adds clock on GPIO 7)
* LiPo battery + soft-power regulator (GPIO 20)
* Single button (GPIO 3)

## Quick start

Requires [ESP-IDF v6.1](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32c3/get-started/index.html):

```bash
# BLE firmware — control app: serve webapp/oppcontrol.html over HTTPS
# (Web Bluetooth, Chrome/Edge; iOS Safari is not supported)
cd poi_firmware
idf.py build
idf.py -p [PORT] flash monitor

# Wi-Fi firmware — control page: served by the poi itself at http://<poi-ip>/
# (fresh builds contain no credentials: the placeholder join fails after
#  ~15 s, then the poi opens its PoiSetup-XXXX network — see
#  poi_mirror_poi/README.md)
cd poi_mirror_poi
idf.py build
idf.py -p [PORT] flash monitor
```

Variant build commands (25 px / 55 px) are in each firmware's README.

## Online flasher & control apps

* **Web flasher**: flash any firmware from this repo directly in the browser:
  <https://5ch4um1.es/esp-flash/> (Chrome/Edge over HTTPS with USB serial).
  Pick the **firmware version** (BLE or poi-mirror-poi/Wi-Fi) and the
  **hardware variant** (20 px / 25 px WS2812 or 55 px APA102).
  ⚠️ **Warning:** a wrong firmware/variant combination will not work with
  your poi.
* **BLE control app**: <https://5ch4um1.es/oppcontrol.html> (same app as
  `webapp/oppcontrol.html`).
* **Wi-Fi control page**: served by the poi itself at `http://<poi-ip>/`
  (embedded: single poi, includes the Wi-Fi setup section); hosted copy:
  <https://5ch4um1.es/wifi-control.html>, deployed from
  `webapp/wifi-control.html` — controls up to **two poi at once** (A/B
  slots) plus **Find poi** discovery, which lists every poi on your Wi-Fi
  automatically (no IP typing needed).
* **Poi Mirror app** (modified copy with Wi-Fi-poi strike/colour support and
  Find poi discovery): <https://5ch4um1.es/poi-mirror.html> — original app
  by Nick Woolsey: <https://playpoi.com/poi-mirror/>.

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