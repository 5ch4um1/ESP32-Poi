# Web Apps

Single-file web control apps for the Open Pixel Poi firmwares in this repo.
No build step, no dependencies — plain HTML/JS.

| File | For | Hosted copy |
|---|---|---|
| `oppcontrol.html` | BLE firmware (`poi_firmware/`) | <https://5ch4um1.es/oppcontrol.html> |

## oppcontrol.html (BLE)

Uses the Web Bluetooth API.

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

### Protocol notes

The app only speaks commands the firmware implements (see `poi_firmware/main/main.c`,
`poi_comm_code_t`). Streaming frames are raw RGB, 20 pixels × 4 frames per
packet (`PIXELS` is hardcoded for the standard 20 px strip); the radio rate
is fixed at 300 Hz (not user-adjustable). Brightness for streamed patterns is
applied client-side before sending.

## Deploy

Copy the files into your web server's document root, e.g.:

```bash
scp oppcontrol.html root@your-server:/var/www/vhosts/your-domain.es/httpdocs/
```
