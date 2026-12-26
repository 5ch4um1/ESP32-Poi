# BLE Streaming Firmware (`poi_firmware`)

ESP32-C3 firmware compatible with [Open Pixel Poi](https://openpixelpoi.com) boards,
designed for Poi and other flow props. WS2812/WS2813 (NeoPixel) and
APA102/SK9822 (Dot Star) strips — see [Firmware variants](#firmware-variants).

This is the main **BLE streaming** firmware: high-performance POV
(Persistence of Vision) rendering, multiple pattern banks/slots, procedural
animations, and a low-latency BLE streaming mode for real-time control.

## Getting Started

### Prerequisites
* **ESP-IDF v6.1** (tested; v6.0 also builds)
* **Hardware**: ESP32-C3 based Open Pixel Poi hardware (standard 20 × WS2812; 25 px WS2812 and 55 px APA102 variants via build options)

### Build & Flash
```bash
idf.py build
idf.py -p [PORT] flash monitor
```

## How it Works

* **LittleFS**: pattern files (`.bin`) in 3 banks × 5 slots. File format:
  `[height][width_hi][width_lo]` followed by `height × width × 3` RGB bytes.
* **NimBLE**: config + high-speed streaming protocol (Nordic-UART-style UUIDs).
* **RMT**: flicker-free WS2812B timing.
* **DMA ring buffer**: streaming-mode frame buffer to mitigate BLE jitter.

## Onboard Animations

The firmware implements four procedural animations (`CC_SET_ANIMATION` 0–3):
Rainbow, Fire, Ocean, Matrix. They override pattern-file playback until a
bank/slot change or a new upload. Uploaded pattern files play from LittleFS.

## Firmware variants

Hardware is chosen at compile time via CMake options (see `CMakeLists.txt`):

| Variant | Build command | Target hardware |
|---|---|---|
| 20 px WS2812 (default) | `idf.py build` | standard Open Pixel Poi |
| 25 px WS2812 | `idf.py -B build_25ws build -DLED_COUNT=25` | 25 px WS2812 strips |
| 55 px APA102 | `idf.py -B build_55apa build -DLED_COUNT=55 -DLED_APA102=1` | APA102/SK9822 "Dot Star" strips (data GPIO6, clock GPIO7) |

All variants are also available in the web flasher at
<https://5ch4um1.es/esp-flash/> — ⚠️ make sure to select the variant that
matches your hardware.

## Compatibility

The firmware is compatible with the original Open Pixel Poi mobile apps
(mitchlol/Open-Pixel-Poi): same comm-code table (0–20), original response
framing (`[0xD0][len][code…][0xD1]`), FW version 2, pattern upload format,
device rename, and brightness/speed option handling. It adds extensions the
original apps never send (streaming 21–25, explicit shuffle 26/27, config 23).

## Usage & Controls (button, GPIO 3)

* **Single Click**: cycle pattern slot (0–4)
* **Hold 0.5s**: battery voltage on the strip
* **2× Click + Hold**: bank select / shuffle
* **3× Click + Hold**: brightness level
* **4× Click + Hold**: POV speed preset
* **Hold 2s**: power off (deep sleep); click to wake

## Streaming Mode

Real-time control of every LED over BLE:

* Raw RGB frames, 20 px × 4 frames per packet (standard 20 px layout), up to 500 Hz (app uses 300 Hz)
* Web app: [`webapp/oppcontrol.html`](../webapp/oppcontrol.html),
  live at <https://5ch4um1.es/oppcontrol.html>

### Compatible Controllers
* **Smartwatch controller (ESP32-C6)**:
  [waveshare-amoled-2.06-esp32c6.ble-esp32-poi-streaming](https://github.com/5ch4um1/waveshare-amoled-2.06-esp32c6.ble-esp32-poi-streaming)

## Battery Management

* **< 3.45V**: emergency SOS mode (pulsing red)
* **< 3.40V**: automatic shutdown to protect the LiPo