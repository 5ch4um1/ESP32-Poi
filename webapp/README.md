# Web App — oppcontrol.html

Single-file web control app for the Open Pixel Poi (BLE streaming firmware).
No build step, no dependencies — it's plain HTML/JS using the Web Bluetooth API.

## Usage

1. Serve it over **HTTPS** (Web Bluetooth requires a secure context) and open it
   in Chrome/Edge (desktop or Android). iOS Safari does not support Web Bluetooth.
2. Press **ADD POI** and pick your "Open Pixel Poi" device.
3. Tabs:
   - **Connect** — device list, battery/storage info, onboard brightness, speed gears, FW version
   - **Onboard** — the 4 firmware animations, shuffle on/off + interval, bank/slot
     buttons, image upload → pattern slot upload
   - **Patterns** — browser-rendered streamed patterns (fire, lava, ocean, …),
     palettes, text/image content, START/STOP stream (fixed 300 Hz radio rate)
   - **Sound** — mic/sensor-driven patterns (streamed; start the stream first)

## Deploy

Copy `oppcontrol.html` into your web server's document root, e.g.:

```bash
scp oppcontrol.html root@your-server:/var/www/vhosts/5ch4um1.es/httpdocs/
```

A live copy is available at <https://5ch4um1.es/oppcontrol.html>.

## Protocol notes

The app only speaks commands the firmware implements (see `poi_firmware/main/main.c`,
`poi_comm_code_t`). Streaming frames are raw RGB, 20 pixels × 4 frames per packet;
the radio rate is fixed at 300 Hz (not user-adjustable). Brightness for streamed
patterns is applied client-side before sending.