# Tests

Automated test harnesses used while developing the firmwares in this repo.
Run them from anywhere — hardcoded paths were replaced by env vars (below).

## Contents

| Script | Target | Needs |
|---|---|---|
| `wifi_poi_test.py` | `poi_mirror_poi` Wi-Fi firmware | poi on the LAN, Python deps |
| `ble_test.py` | BLE firmware ("Open Pixel Poi") | BLE-advertising poi, `bleak` |
| `compat_test.py` | BLE wire-format compatibility with the *original* app | same |
| `color_test.py` | BLE + camera color verification | BLE poi, camera, ffmpeg |
| `device_color_test.py` | per-device color verification (≥2 BLE pois) | 2+ BLE pois, camera |
| `ui_test.py` | headless smoke test of the BLE control UI | Chromium, playwright |
| `opp-test.html` | the test UI page `ui_test.py` drives | — |

## Environment

Python 3.10+:

```bash
python3 -m venv .venv && . .venv/bin/activate
pip install bleak websocket-client pillow playwright
```

(`bleak` for the BLE tests, `pillow` for the camera analysis, `playwright`
only for `ui_test.py`; `wifi_poi_test.py` is stdlib + pillow-for-`--camera`.)

Camera tests additionally need `ffmpeg` (with v4l2 support) and `v4l2-ctl`
(v4l-utils), plus a UVC camera on `/dev/video0`.

### Env vars (all optional)

- `POI_SHOT_DIR` — captured frames go here (default: `tests/shots/`, gitignored)
- `POI_CAM_DEV` — camera device (default `/dev/video0`)
- `POI_TEST_URL` — page for `ui_test.py` (default: the hosted
  `https://5ch4um1.es/opp-test.html`; point it at the local copy with
  `file://$PWD/opp-test.html` or a local http server)
- `POI_CHROMIUM` — Chromium binary for `ui_test.py` (default `/usr/bin/chromium`)

## 1. `wifi_poi_test.py` — the Wi-Fi firmware suite

The main regression suite for `poi_mirror_poi`. Checks the HTTP API (state,
all 16 modes, palettes, sliders, base colour, flash/identify/blank/clear,
AP scan), WebSocket (text commands, binary live frames, idle-timeout
behaviour) and UDP `POI1` streaming — optionally camera colour checks and
an idle soak.

```bash
python wifi_poi_test.py --ips 10.0.0.128,10.0.0.244    # one or more pois
python wifi_poi_test.py --ips <ip> --soak 60           # + 60 s idle re-check
python wifi_poi_test.py --ips <ip> --camera            # + visual colour checks
python wifi_poi_test.py --ips <ip> --no-api            # skip the API section
```

* Finding the poi IP: serial boot log (`connected to ... http://<ip>/`), the
  router's client list, or the hosted control app's **Find pois** button.
* Expected result: `==== N/N checks passed ====` (51 checks per poi incl.
  the soak check; the two-poi run above gives 102/102). Exit code 0 = all
  passed. Sections are exception-guarded, so one hang cannot hide the rest.
* `--leds` must match the hardware (20/25/55); the suite restores a sane
  state at the end of each poi's run.
* The UDP test uses a seq base of `0x40000000` — the firmware drops packets
  whose seq is not newer than the last seen one, so always run a fresh
  process (or let the WS binary test advance seq first).

## 2. BLE tests (`ble_test.py`, `compat_test.py`)

For the BLE firmware variants (flash a BLE build from the web flasher).
Both scan for devices advertising as **"Open Pixel Poi"** and speak the
GATT protocol the control apps use — no arguments, the first advertising
poi is used:

```bash
python ble_test.py       # endpoint/protocol test vs the opp-test.html wire format
python compat_test.py    # speaks the ORIGINAL Open Pixel Poi app wire format
```

`compat_test.py` verifies old-app compatibility and restores the poi's
original name afterwards.

## 3. Camera / colour tests (`color_test.py`, `device_color_test.py`, `wifi_poi_test.py --camera`)

These verify the LEDs *actually emit* the commanded colours, seen through a
camera. All of them use **baseline diffs**: capture a dark baseline, drive a
solid colour, then measure the dominant hue of the pixels that changed and
are saturated — ambient light cannot fake a result:

* `color_test.py` — BLE: every advertising poi shows solid red/green/blue;
  a frame per colour; PASS/FAIL per colour from the hue statistics.
* `device_color_test.py` — needs **≥2 BLE pois**; blacks out all *other*
  pois for the whole run, then tests black/red/green per device.
* `wifi_poi_test.py --camera` — same idea over the Wi-Fi API: red/green
  base colours plus a white-flash brightness check.

### Visual verification requires a vision-capable LLM (or a human)

The scripts only compute hue statistics. Deciding whether a capture is
*valid* — is the poi in frame, is the strip visible, is room light washing
out the colours, does an animation look right — is a **visual judgement**.
In this project's workflow the agent ran the capture script and then looked
at the JPEGs in `POI_SHOT_DIR` itself (vision capabilities) to confirm the
scene before trusting PASS/FAIL. An agent without vision should either skip
the camera tests or ask a human/vision model to review the frames.

Guidance learned the hard way:

* **Dim the room.** Bright ambient light washes out LED glow and makes the
  colour checks unreliable (the diff thresholds assume a dark scene).
* **Lock the exposure** for consistent frames — the scripts do this
  (`v4l2-ctl auto_exposure=1 exposure_time_absolute=150`) and restore auto
  exposure afterwards.
* **Let the camera settle ~1.2 s** before each shot (done in the scripts).
* If a camera check fails oddly, **look at the frames first** — "LEDs out
  of frame" or "room too bright" masquerade as firmware bugs.
* Without a camera, skip `--camera` / the colour scripts: the protocol
  checks (API/WS/UDP/BLE) are sufficient for regression testing.

## 4. `ui_test.py` — headless control-UI smoke test

Drives `opp-test.html` (the BLE control test page, included here) in system
Chromium via playwright: asserts the nav/tab elements exist, switches every
tab, screenshots each into `POI_SHOT_DIR`, and fails on any console error.

```bash
python ui_test.py                                  # hosted URL by default
POI_TEST_URL="file://$PWD/opp-test.html" python ui_test.py   # local copy
```

## Flashing & hardware notes (for reference)

* Build/flash instructions: `../poi_mirror_poi/README.md` (ESP-IDF 6.x,
  target esp32c3). Web-flash images are merged with esptool at offsets
  `0x0/0x8000/0x10000`.
* USB sticks can wedge (`OSError: [Errno 71] Protocol error`) — a physical
  unplug/replug fixes it; no software reset worked from userspace.
* `idf.py monitor` resets the chip when it connects — the fresh boot log is
  the easiest way to find a Wi-Fi poi's IP (`connected to ..., http://<ip>/`).

## Notes for agents

* Run the Wi-Fi suite against every firmware change you can reach; the
  25 px / 55 px variants were **build-verified only** (no hardware available)
  — flag that limitation in any test report.
* Tests change device settings; `wifi_poi_test.py` restores a sane state
  per poi. `--leds` must match the hardware or the restore is wrong.
* Keep captures out of git: `POI_SHOT_DIR` defaults to `tests/shots/`,
  which is gitignored.
