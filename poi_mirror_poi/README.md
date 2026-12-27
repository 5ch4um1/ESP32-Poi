# poi-mirror-poi (Wi-Fi firmware)

Wi-Fi variant of the [Open Pixel Poi](https://openpixelpoi.com) firmware for the
ESP32-C3 poi board: it replaces the BLE link with Wi-Fi. It runs 14 local
animations and 16 palettes, acts as a pixel receiver for live streaming
(WebSocket **and** UDP), and has a **Mirror** mode made for the
[Poi Mirror](https://playpoi.com/poi-mirror/) practice app: a steady base
colour with network-triggered strike flashes.

The whole control UI is embedded in the firmware — there is no app to install.

## Links

* **Web flasher** (all firmwares, all hardware variants):
  <https://5ch4um1.es/esp-flash/> — choose firmware version **poi-mirror-poi**
  and your hardware variant. ⚠️ Pick the combination that matches your poi.
* **Control page** (embedded): `http://<poi-ip>/` — the poi serves it itself.
* **Control page** (hosted copy, deployed from `webapp/wifi-control.html`):
  <https://5ch4um1.es/wifi-control.html> — dual-poi (A/B) control plus
  **Find poi** discovery.
* **Poi Mirror app** (modified copy with Wi-Fi-poi support):
  <https://5ch4um1.es/poi-mirror.html> — original app by Nick Woolsey:
  <https://playpoi.com/poi-mirror/>.

## Hardware & variants

| Variant | Build command | Target hardware |
|---|---|---|
| 20 px WS2812 (default) | `idf.py build` | standard Open Pixel Poi |
| 25 px WS2812 | `idf.py -B build_25ws build -DLED_COUNT=25` | 25 px WS2812 strips |
| 55 px APA102 | `idf.py -B build_55apa build -DLED_COUNT=55 -DLED_APA102=1` | APA102/SK9822 "Dot Star" strips (data GPIO6, clock GPIO7) |

Shared hardware (20 px variant): WS2812 data on GPIO 6, button on GPIO 3,
soft-power regulator on GPIO 20, battery monitor on ADC1 channel 2.

## Wi-Fi configuration — IMPORTANT

The repository default credentials are **placeholders**:

```c
#define POI_WIFI_SSID  "wifi-network-name"   /* main/net.c */
#define POI_WIFI_PASS  "wifi-password"
```

**Never commit real credentials.** For a private build, override them on the
build line — the source stays clean:

```bash
idf.py build -DPOI_WIFI_SSID=\"YourNetwork\" -DPOI_WIFI_PASS=\"YourPassword\"
```

Behaviour (all switches at the top of `main/net.c`):

* Saved credentials (from the control page or `/api/wifi`, stored in NVS)
  always win over the compiled-in ones.
* `POI_WIFI_SETUP_AP` (default **1**): if the poi cannot join the compiled-in
  / saved network, it falls back to the setup access point `PoiSetup-XXXX`
  (password `poipoi1234`, control page at <http://192.168.4.1/>).
* `POI_WIFI_AP_FIRST` (default **0** — the hard-coded Wi-Fi stays the
  default): set to 1 for "autoconfig" behaviour — on a fresh poi (nothing
  saved in NVS yet) the setup AP comes up **immediately** so a new owner can
  enter their Wi-Fi right away. After a network has been saved, normal boot
  behaviour resumes.
* **The webflasher builds** of this firmware ship with the placeholder
  credentials **and** `POI_WIFI_AP_FIRST=1`: a freshly flashed poi opens
  `PoiSetup-XXXX` at once, and the owner sets up Wi-Fi once via
  <http://192.168.4.1/> after flashing (no credentials are baked into the
  distributed images).
* If the saved network cannot be joined within 15 s, the setup AP returns.
* **No captive portal** — the poi deliberately does not answer DNS or
  internet-check probes, so it never interferes with the phone's connectivity
  checks (phones often keep mobile data active anyway and would not show a
  sign-in popup). After joining `PoiSetup-XXXX`, open <http://192.168.4.1/>
  manually in a browser.
* **Setup-first control page**: while the poi runs its setup AP (`"ap":1` in
  `/api/state`) the page shows the Wi-Fi card first and hides the LED
  controls; they unlock automatically once the poi has joined a network.
* No mDNS — use the IP address (the firmware prints it on the serial console
  at boot; a DHCP reservation is recommended).

## Buttons & power

* Short press: next mode. Double click: next palette. Triple click: battery
  level. Long press (2 s): shutdown animation + light sleep (button wakes it).
* Settings (mode, palette, brightness, LED count, speed, auto-rotate, base
  colour) are kept in NVS and saved automatically two seconds after a change.
* Battery auto-shutdown is off by default; enable it on the control page if
  your board has the battery divider.

## Modes & palettes

* Modes 0–13: Flow, Rainbow, Plasma, Fire, Ocean, Aurora, Comet, Stripes,
  Sparkle, Breathe, **Party**, Vortex, Ghosts, Strobe. Mode 14: Mirror.
  Mode 15: Live.
* Palettes: Rainbow, Party, Ocean, Forest, Lava, Heat, Cloud, Sunset,
  Sunrise, Autumn, Winter, Candy, Aurora, Cyber, White, FireIce.

> **Party** is an integer-only theatre-marquee chase. An earlier
> sinf-hash-based "colour pops" version hung the system about a second after
> it started rendering (the state mutex became unacquirable for the
> HTTP/settings tasks while rendering kept cycling it); the root cause was
> not fully pinned down, so Party was replaced with a cheap geometric
> animation instead. Everything else was verified stable on real hardware.
>
> **Lock-scoping fix**: testing later caught the device as a "zombie" —
> Wi-Fi, ping and the discovery beacon still alive, but the HTTP server
> dead. `render_frame()` held the state mutex across `poi_refresh()` (the
> actual RMT LED write); if that call ever blocked, the mutex was held
> forever and every HTTP worker piled up on it (same class of failure as
> the Party hang above). The pixel push now happens *outside* the mutex:
> if the LED driver ever stalls, only the strip freezes — the control
> plane, buttons and beacon stay responsive.

## Control page

The embedded page lets you (the hosted copy in `webapp/` controls up to two
poi at once — broadcast — has no Wi-Fi section, and adds the **Find poi**
discovery list):

* pick any of the 14 animations / Mirror / Live, and any palette
* set brightness, speed, LED count (adapts to the variant via `ledsMax`)
  and automatic animation rotation
* set the Mirror base colour, send flash bursts, identify two poi (red/blue),
  blank the strip
* stream a test rainbow to Live mode over WebSocket (~40 fps)
* scan for and change Wi-Fi networks
* sleep, reboot or factory reset

## Discovery (Find poi on the network)

While connected to a Wi-Fi network, a poi announces itself so the hosted
control app's **Find poi** button can list it without typing an IP:

* Every new DHCP lease triggers an immediate **HTTPS announcement**:
  `POST https://5ch4um1.es/api/poi-discover` with
  `{"name","mac","ip","token"}` — TLS, verified against the embedded
  ISRG Root X1 bundle, so nothing sensitive travels in cleartext. It
  retries every 15 s until an announcement succeeds, then settles at a
  60 s interval. Announcements require `POI_DISCOVER_TOKEN` (empty =
  discovery disabled; private builds pass it on the build line:
  `idf.py build -DPOI_DISCOVER_TOKEN=\"...\"`) so strangers cannot inject
  fake entries. Legacy builds still send a plain UDP beacon
  `POI <name> <mac> <ip>` → `5ch4um1.es:31337`; the daemon accepts both
  paths.
* The server (`poi-discover`, a small stdlib-only Python daemon running as
  `poi-discover.service`) writes one JSON file per network into the web
  root: the file name is `l-<sha256(source-ip)[0:16]>.json`, where the
  source IP is the network's public egress address. Files cannot be
  enumerated by strangers, and a poi only ever shows up in the scan lists
  of devices behind the same router.
* The hosted app hashes its own egress IP the same way, fetches that file
  and re-checks every 5 s, so newly connected poi appear automatically.
  Entries older than 15 min are ignored; files untouched for 1 h are pruned.
* `POI_BEACON=0` (build flag) disables beacons entirely. Nothing else
  leaves the poi — no credentials, no pixels, just name/MAC/IP.

## HTTP API

All commands are simple `GET` requests returning JSON, with
`Access-Control-Allow-Origin: *` so local mirror pages can call them.

| Endpoint | Parameters | Meaning |
|---|---|---|
| `/api/state` | – | full state: names, mode, palette, brightness, LED count, `ledsMax`, speed, battery, IP, fps, … |
| `/api/set` | `bri=0..255`, `leds=1..N`, `speed=1..255`, `mode=0..15`, `pal=0..15`, `auto=0..120`, `batt=0/1`, `base=RRGGBB` | change any subset |
| `/api/flash` | `r,g,b` (0..255), `ms` (10..10000), `style=0/1`, `level` | overlay a strike flash |
| `/api/identify` | `r,g,b`, `ms`, `blinks` | blink a colour over the current mode |
| `/api/blank` | `ms` | blank the strip for a moment |
| `/api/clear` | – | cancel flash, identify and blank |
| `/api/wifi` | `ssid`, `pass` | save credentials and restart |
| `/api/scan` | – | scan for access points |
| `/api/reboot` | – | restart |
| `/api/sleep` | – | shutdown animation, then light sleep |
| `/api/reset` | – | erase settings and Wi-Fi credentials, restart |

## WebSocket

Connect to `ws://<poi-ip>/ws`.

**Binary live pixels** – each frame is `[0x01][count][R G B ...]`. Sending a
frame switches the poi to Live mode. Frames older than 900 ms stop being
shown; Live then displays a slow blue "ready" dot.

**Text commands** – one command per message:

```
B r g b              base colour for Mirror
M 14 | M mirror      Mirror mode (steady base + flashes)
M 15 | M live        Live mode
M 0..13              animation
P 0..15              palette
L 0..255             brightness
N 1..N               number of strip LEDs in use (patterns scale to it)
S 1..255             speed
A 0..120             auto-rotate seconds (0 = off)
F r g b ms [style] [level]   flash overlay
I r g b [ms] [blinks]        identify blink
Z ms                 blank
X                    clear overlays
R                    leave Mirror, back to the previous mode
```

## UDP live pixels

The poi listens on UDP port 5005. Two layouts are accepted:

* `"POI1"` + little-endian 32-bit sequence + 1-byte pixel count + RGB pixels
  — header is **9 bytes**, then `count × 3` RGB bytes:
  `[P][O][I][1][seq0..seq3][count][R G B ...]`
* a bare RGB buffer whose length is a multiple of 3

The first valid packet switches to Live mode. (Fix note: the original draft
read the count byte from offset 6 and pixels from offset 7 — inside the seq
field — so **every POI1 packet was rejected**; offsets are corrected here.)

## Browser notes (hosted pages)

The poi speaks plain `http://`/`ws://` on your LAN. A page hosted over HTTPS
**can** reach it in current Chrome/Edge: requests to private IP literals are
exempt from mixed-content blocking, gated behind a one-time **Local Network
Access** permission prompt (press *Allow*). Older browsers still block it —
use the poi's own embedded page or open the hosted copy from a local file.

## Build & flash

Requires ESP-IDF v6.1 (the project also builds with v6.0):

```bash
cd poi_mirror_poi
idf.py set-target esp32c3
idf.py build                       # 20 px WS2812, placeholder Wi-Fi
idf.py -p /dev/ttyACM0 flash monitor
```

Private Wi-Fi build: see [Wi-Fi configuration](#wi-fi-configuration--important).
Discovery beacons are on by default; disable with `idf.py build -DPOI_BEACON=0`.

## Testing

[`tests/wifi_poi_test.py`](../tests/tests.md) automates the whole stack
against real hardware: all 16 modes, palettes, sliders, overlays, Wi-Fi
scan, WebSocket text commands, binary live frames + timeout, and UDP POI1
frames — 51/51 checks pass per poi on the 20 px hardware (a two-poi run
gives 102/102). It also has an optional `--camera` mode for visual colour
verification via webcam; validating the captured frames needs a
vision-capable agent or a human (see `tests/tests.md`):

```bash
python tests/wifi_poi_test.py --ips <poi-ip>          # API/WS/UDP
python tests/wifi_poi_test.py --ips <poi-ip> --camera # + webcam colour tests
```

## Notes

* The regulator pin is held low through light sleep (the pad state is latched,
  so the LED rail stays off) and driven high again on wake.
* The setup AP password is compiled in (`AP_PASS` in `main/net.c`).
