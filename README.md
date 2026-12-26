# ESP32-Poi

A collection of ESP32-C3 firmwares for [Open Pixel Poi](https://openpixelpoi.com)
boards and DIY flow props (WS2812/WS2813 strips). Each variant lives in its own
folder with its own README; they share the same hardware and the same web
control app.

| Folder | Link type | Description |
|---|---|---|
| [`poi_firmware/`](poi_firmware/README.md) | **BLE** | Main firmware: POV pattern playback (3 banks × 5 slots in LittleFS), 4 onboard animations, low-latency BLE streaming |
| [`webapp/`](webapp/README.md) | — | Single-file Web Bluetooth control app (`oppcontrol.html`) |
| *wifi* *(next)* | **Wi-Fi** | Wi-Fi variant of the control link |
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

## Online flasher & control app

* **Web flasher**: you can flash all firmwares here in the webflasher:
  <https://5ch4um1.es/esp-flash/> (Chrome/Edge over HTTPS with USB serial).
  ⚠️ **Warning:** make sure to select the firmware variant that matches your
  hardware (20 px / 25 px WS2812 or 55 px APA102) — the wrong variant will
  not work with your strip.
* **Online control app**: you might find an online version of the control
  app at <https://5ch4um1.es/oppcontrol.html> (same app as
  `webapp/oppcontrol.html`).

## Original-project compatibility

The BLE firmware speaks the original Open Pixel Poi BLE protocol (comm codes,
response framing, FW version 2, pattern format), so the original mobile apps
keep working, while adding streaming/shuffle extensions for our own apps.

## License

See [LICENSE](LICENSE).