# Tests

Automated test harnesses used while developing the firmwares in this repo.
Run them from anywhere — hardcoded paths were replaced by env vars (below).

## Contents

| Script | Target | Needs |
|---|---|---|
| `ble_test.py` | BLE firmware ("Open Pixel Poi") | BLE-advertising poi, `bleak` |
| `compat_test.py` | BLE wire-format compatibility with the *original* app | same |
| `color_test.py` | BLE + camera color verification | BLE poi, camera, ffmpeg |
| `device_color_test.py` | per-device color verification (≥2 BLE poi) | 2+ BLE poi, camera |
| `ui_test.py` | headless smoke test of the BLE control UI | Chromium, playwright |
| `opp-test.html` | the test UI page `ui_test.py` drives | — |

## Environment

Python 3.10+:

```bash
python3 -m venv .venv && . .venv/bin/activate
pip install bleak websocket-client pillow playwright
```

(`bleak` for the BLE tests, `pillow` for the camera analysis, `playwright`
only for `ui_test.py`.)

Camera tests additionally need `ffmpeg` (with v4l2 support) and `v4l2-ctl`
(v4l-utils), plus a UVC camera on `/dev/video0`.

### Env vars (all optional)

- `POI_SHOT_DIR` — captured frames go here (default: `tests/shots/`, gitignored)
- `POI_CAM_DEV` — camera device (default `/dev/video0`)
- `POI_TEST_URL` — page for `ui_test.py` (default: the hosted
  `https://5ch4um1.es/opp-test.html`; point it at the local copy with
  `file://$PWD/opp-test.html` or a local http server)
- `POI_CHROMIUM` — Chromium binary for `ui_test.py` (default `/usr/bin/chromium`)

## 1. BLE tests (`ble_test.py`, `compat_test.py`)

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

## 2. Camera / colour tests (`color_test.py`, `device_color_test.py`)

These verify the LEDs *actually emit* the commanded colours, seen through a
camera. All of them use **baseline diffs**: capture a dark baseline, drive a
solid colour, then measure the dominant hue of the pixels that changed and
are saturated — ambient light cannot fake a result:

* `color_test.py` — BLE: every advertising poi shows solid red/green/blue;
  a frame per colour; PASS/FAIL per colour from the hue statistics.
* `device_color_test.py` — needs **≥2 BLE poi**; blacks out all *other*
  poi for the whole run, then tests black/red/green per device.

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

## 3. `ui_test.py` — headless control-UI smoke test

Drives `opp-test.html` (the BLE control test page, included here) in system
Chromium via playwright: asserts the nav/tab elements exist, switches every
tab, screenshots each into `POI_SHOT_DIR`, and fails on any console error.

```bash
python ui_test.py                                  # hosted URL by default
POI_TEST_URL="file://$PWD/opp-test.html" python ui_test.py   # local copy
```

## Flashing & hardware notes (for reference)

* Build/flash instructions: `../poi_firmware/README.md` (ESP-IDF 6.x,
  target esp32c3). Web-flash images are merged with esptool at offsets
  `0x0/0x8000/0x10000`.
* USB sticks can wedge (`OSError: [Errno 71] Protocol error`) — a physical
  unplug/replug fixes it; no software reset worked from userspace.
* `idf.py monitor` resets the chip when it connects — the fresh boot log is
  the easiest way to see what the firmware prints.

## Notes for agents

* The 25 px / 55 px variants were **build-verified only** (no hardware
  available) — flag that limitation in any test report.
* Keep captures out of git: `POI_SHOT_DIR` defaults to `tests/shots/`,
  which is gitignored.
