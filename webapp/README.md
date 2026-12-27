# Web Apps

Single-file web control apps for the Open Pixel Poi firmwares in this repo.
No build step, no dependencies — plain HTML/JS.

| File | For | Hosted copy |
|---|---|---|
| `oppcontrol.html` | BLE firmware (`poi_firmware/`) | <https://5ch4um1.es/oppcontrol.html> |
| `wifi-control.html` | Wi-Fi firmware (`poi_mirror_poi/`) | <https://5ch4um1.es/wifi-control.html> |

The **Poi Mirror** practice app (modified copy with Wi-Fi-poi strike/colour
support and Find poi discovery) is hosted at
<https://5ch4um1.es/poi-mirror.html>; the original is by Nick Woolsey at
<https://playpoi.com/poi-mirror/>.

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

## wifi-control.html (Wi-Fi)

Hosted control page for the Wi-Fi firmware (`poi_mirror_poi/`). It controls
**up to two poi at once** — the **Poi A / Poi B** address fields (remembered
in localStorage) — plus a **Find poi** discovery button:

* **Find poi / discovery**: connected poi announce themselves over
  **HTTPS** (`POST /api/poi-discover`, token-authenticated; legacy builds
  use a tiny UDP beacon on `:31337`) to the discovery server
  (see *Discovery* in `poi_mirror_poi/README.md`). The
  server keeps one JSON file per network, keyed by a hash of the network's
  public egress IP — so the list is automatically scoped to *your* Wi-Fi and
  strangers cannot enumerate it. The app hashes its own egress IP (via
  `api.ipify.org`) the same way, fetches that file and re-checks every 5 s,
  so newly connected poi appear by themselves. Needs the hosted https page
  and an IPv4 internet connection.
* Unlike the embedded page, the hosted copy has **no Wi-Fi setup section** —
  Wi-Fi configuration happens on the poi's own page (`http://192.168.4.1/`
  during setup, `http://<poi-ip>/` afterwards).
* Every control (modes, palette, sliders, colours, flash, live test stream,
  power commands) **broadcasts to all connected poi**; *Identify* targets
  one poi (A red / B blue) on purpose, so you can tell them apart before
  mapping tracks in the mirror app.
* The poi speaks plain `http://`/`ws://`. From an HTTPS-hosted page, current
  Chrome/Edge allow requests to private IP literals once you grant the
  **Local Network Access** permission (press *Allow* on the prompt). Older
  browsers block it — use the poi's own embedded page instead.
* Live test stream (WebSocket) and all controls behave like the embedded
  page's — broadcast to every connected poi (the embedded page controls the
  one poi it is served from); see `poi_mirror_poi/README.md` for the
  API/protocol.

## Deploy

Copy the files into your web server's document root, e.g.:

```bash
scp oppcontrol.html wifi-control.html root@your-server:/var/www/vhosts/5ch4um1.es/httpdocs/
```

### Discovery server (`Find poi`)

`wifi-control.html`'s **Find poi** button needs the beacon receiver
(`poi-discover.py`, see *Discovery* in `poi_mirror_poi/README.md`) running
on the same server:

```bash
scp poi-discover.py root@your-server:/usr/local/bin/
scp poi-discover.service root@your-server:/etc/systemd/system/
# adjust User/Group/ReadWritePaths to your web server setup, then:
ssh root@your-server 'systemctl daemon-reload && systemctl enable --now poi-discover'
```

The service writes `l-*.json` into a directory under the document root
(here `httpdocs/poi/`). The HTTP listener binds `127.0.0.1:31338` only and
is fronted by nginx (`location = /api/poi-discover`, proxying with
`X-Real-IP`); set the shared secret in the service environment
(`POI_DISCOVER_TOKEN`, e.g. via an override.conf) — never commit it. The
legacy udp/31337 stays reachable from the internet for old firmware.
