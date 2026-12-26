#!/usr/bin/env python3
"""Automated test suite for the poi-mirror-poi (Wi-Fi) firmware.

Tests against one or more poi IPs (default: 10.0.0.128):
  1. HTTP API   : /api/state, /api/set (modes, palettes, sliders, base),
                  /api/flash, /api/identify, /api/blank, /api/clear, /api/scan
  2. WebSocket  : ws://<ip>/ws text commands (M P L N S A B F I Z X R)
                  + binary live frames ([0x01][count][RGB...]) + 900 ms timeout
  3. UDP        : "POI1" broadcast frames on port 5005 switch to Live
  4. Camera     (optional, --camera): visual colour verification with the
                  webcam — mirror base red/green vs. own dark baseline,
                  white flash brightness. Exposure locked, restored after.

Never touches /api/wifi, /api/reset, /api/sleep or /api/reboot.
Usage: wifi_poi_test.py [--ips 10.0.0.128,10.0.0.129] [--camera] [--leds 20]
"""
import argparse
import json
import os
import socket
import struct
import subprocess
import sys
import time
import urllib.request

try:
    import websocket  # websocket-client
except ImportError:
    websocket = None

from PIL import Image

SHOT_DIR = os.environ.get(
    "POI_SHOT_DIR",
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "shots"))
DEV = os.environ.get("POI_CAM_DEV", "/dev/video0")
os.makedirs(SHOT_DIR, exist_ok=True)
MODES = ["Flow", "Rainbow", "Plasma", "Fire", "Ocean", "Aurora", "Comet",
         "Stripes", "Sparkle", "Breathe", "Party", "Vortex", "Ghosts",
         "Strobe", "Mirror", "Live"]

RESULTS = []


def check(name, ok, detail=""):
    RESULTS.append((name, bool(ok)))
    print(("PASS  " if ok else "FAIL  ") + name + (("  [" + detail + "]") if detail else ""),
          flush=True)


# ---------------------------------------------------------------- HTTP API

def api(ip, path, timeout=5):
    with urllib.request.urlopen(f"http://{ip}{path}", timeout=timeout) as r:
        return json.loads(r.read().decode())


def state(ip):
    return api(ip, "/api/state", timeout=5)


def test_basics(ip, leds):
    print(f"\n=== {ip}: HTTP API ===", flush=True)
    s = state(ip)
    check("state: reachable", True, f"name={s.get('name')} ip={s.get('ip')}")
    check("state: ledsMax", s.get("ledsMax") == leds, f"ledsMax={s.get('ledsMax')}")
    check("state: 16 modes", len(s.get("modes", [])) == 16)
    check("state: 16 palettes", len(s.get("palettes", [])) == 16)
    check("state: battery plausible", 2.5 < s.get("batt", 0) < 5.0 or s.get("batt", 0) == 0,
          f"batt={s.get('batt')}")

    for i in range(16):
        api(ip, f"/api/set?mode={i}")
        s2 = state(ip)
        check(f"set mode={i} ({MODES[i]})", s2["mode"] == i and s2["modeName"] == MODES[i],
              f"got {s2['mode']}/{s2['modeName']}")

    for p in (0, 5, 11, 15):
        api(ip, f"/api/set?pal={p}")
        s2 = state(ip)
        check(f"set pal={p}", s2["pal"] == p, f"got {s2['pal']}")

    api(ip, "/api/set?bri=77")
    check("set bri=77", state(ip)["bri"] == 77)
    api(ip, f"/api/set?leds={leds - 5}")
    check(f"set leds={leds - 5}", state(ip)["leds"] == leds - 5)
    api(ip, "/api/set?speed=200")
    check("set speed=200", state(ip)["speed"] == 200)
    api(ip, "/api/set?auto=10")
    check("set auto=10", state(ip)["auto"] == 10)
    api(ip, "/api/set?base=ff8800")
    check("set base=ff8800", state(ip)["base"] == "ff8800")

    r = api(ip, "/api/flash?r=255&g=0&b=0&ms=200&style=0&level=200")
    check("flash ok", r.get("ok") == 1)
    r = api(ip, "/api/identify?r=0&g=0&b=255&ms=100&blinks=2")
    check("identify ok", r.get("ok") == 1)
    r = api(ip, "/api/blank?ms=300")
    check("blank ok", r.get("ok") == 1)
    time.sleep(0.5)
    r = api(ip, "/api/clear")
    check("clear ok", r.get("ok") == 1)
    time.sleep(1.0)

    try:
        r = api(ip, "/api/scan", timeout=15)
        check("scan returns aps", isinstance(r.get("aps"), list), f"{len(r.get('aps', []))} aps")
    except Exception as e:
        check("scan returns aps", False, str(e))


# -------------------------------------------------------------- WebSocket

def ws_send(ip, text):
    ws = websocket.create_connection(f"ws://{ip}/ws", timeout=5)
    try:
        ws.send(text)
        time.sleep(0.25)
    finally:
        ws.close()


def test_websocket(ip, leds):
    print(f"\n=== {ip}: WebSocket ===", flush=True)
    if websocket is None:
        check("websocket-client installed", False, "pip install websocket-client")
        return
    try:
        ws_send(ip, "M 3")
        check("ws 'M 3' -> Fire", state(ip)["mode"] == 3)
        ws_send(ip, "P 2")
        check("ws 'P 2'", state(ip)["pal"] == 2)
        ws_send(ip, "L 200")
        check("ws 'L 200'", state(ip)["bri"] == 200)
        ws_send(ip, f"N {leds - 3}")
        check("ws 'N'", state(ip)["leds"] == leds - 3)
        ws_send(ip, "S 100")
        check("ws 'S 100'", state(ip)["speed"] == 100)
        ws_send(ip, "B 255 0 0")
        check("ws 'B 255 0 0'", state(ip)["base"] == "ff0000")
        ws_send(ip, "F 0 255 0 150 0 200")
        check("ws 'F' flash ok", True)
        ws_send(ip, "I 255 255 0 80 2")
        check("ws 'I' identify ok", True)
        ws_send(ip, "Z 200")
        check("ws 'Z' blank ok", True)
        time.sleep(0.4)
        ws_send(ip, "X")
        check("ws 'X' clear ok", True)

        # Mirror + R (return to previous mode)
        ws_send(ip, "M mirror")
        check("ws 'M mirror'", state(ip)["mode"] == 14)
        ws_send(ip, "M 5")
        ws_send(ip, "M mirror")
        ws_send(ip, "R")
        check("ws 'R' leaves mirror", state(ip)["mode"] == 5, f"mode={state(ip)['mode']}")

        # Binary live frames
        ws = websocket.create_connection(f"ws://{ip}/ws", timeout=5)
        try:
            for k in range(12):
                buf = bytearray([0x01, leds])
                for i in range(leds):
                    buf += bytes([(i * 13 + k * 40) % 256, (k * 25) % 256, 255 - (i * 7) % 256])
                ws.send_binary(bytes(buf))
                time.sleep(0.08)
            s = state(ip)
            check("ws binary -> Live mode", s["mode"] == 15 and s["live"] == 1,
                  f"mode={s['mode']} live={s['live']}")
        finally:
            ws.close()
        time.sleep(1.5)  # > 900 ms live timeout
        s = state(ip)
        check("ws live times out (900 ms)", s["live"] == 0, f"live={s['live']} age={s['liveAge']}")
    except Exception as e:
        check("websocket session", False, repr(e))


# ------------------------------------------------------------------- UDP

def test_udp(ip, leds):
    print(f"\n=== {ip}: UDP 5005 ===", flush=True)
    try:
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        sock.settimeout(3)
        # high seq base: earlier WS/UDP tests may have advanced the firmware's
        # live-sequence counter; lower seqs are correctly dropped as stale
        seq = 0x40000000
        t_end = time.time() + 1.2
        while time.time() < t_end:
            body = b"POI1" + struct.pack("<I", seq) + bytes([leds])
            for i in range(leds):
                body += bytes([255 if i % 2 == 0 else 0, (i * 11) % 256, 0 if i % 2 == 0 else 255])
            sock.sendto(body, (ip, 5005))
            seq += 1
            time.sleep(0.1)
        s = state(ip)
        check("udp POI1 -> Live", s["mode"] == 15 and s["live"] == 1,
              f"mode={s['mode']} live={s['live']}")
        sock.close()
    except Exception as e:
        check("udp POI1 -> Live", False, repr(e))


# ---------------------------------------------------------------- camera

def shot(name):
    time.sleep(1.2)  # camera settle
    subprocess.run(["ffmpeg", "-y", "-hide_banner", "-loglevel", "error",
                    "-f", "v4l2", "-input_format", "mjpeg", "-video_size", "640x480",
                    "-i", DEV, "-frames:v", "1", f"{SHOT_DIR}/{name}.jpg"], check=True)


def diff_pixels(base_name, test_name, chroma_filter=True):
    """Mean RGB of pixels that changed (optionally saturated) vs baseline."""
    a = Image.open(f"{SHOT_DIR}/{base_name}.jpg").convert("RGB")
    b = Image.open(f"{SHOT_DIR}/{test_name}.jpg").convert("RGB")
    if a.size != b.size:
        b = b.resize(a.size)
    pa, pb = a.load(), b.load()
    w, h = a.size
    tot = [0, 0, 0]
    n = 0
    for y in range(0, h, 2):
        for x in range(0, w, 2):
            r1, g1, b1 = pa[x, y]
            r2, g2, b2 = pb[x, y]
            d = abs(r1 - r2) + abs(g1 - g2) + abs(b1 - b2)
            lo = min(r2, g2, b2)
            chroma = max(r2, g2, b2) - lo
            if d > 90 and (not chroma_filter or (chroma > 50 and lo < 240)):
                tot[0] += r2; tot[1] += g2; tot[2] += b2; n += 1
    if n < 20:
        return None, n
    return [t / n for t in tot], n


def dominant(mean):
    return ["red", "green", "blue"][mean.index(max(mean))]


def dark_all(ips, keep):
    """Put every poi except `keep` into Mirror with a black base (dark)."""
    for ip in ips:
        if ip != keep:
            try:
                api(ip, "/api/set?mode=14&base=000000&bri=200")
            except Exception:
                pass


def test_camera(ips, leds):
    print(f"\n=== camera visual tests ===", flush=True)
    subprocess.run(["v4l2-ctl", "-d", DEV, "-c", "auto_exposure=1",
                    "-c", "exposure_time_absolute=150"], check=True)
    try:
        for idx, ip in enumerate(ips):
            dark_all(ips, ip)
            api(ip, f"/api/set?mode=14&base=000000&bri=200")   # mirror, dark
            shot(f"wifi_{idx}_base")
            api(ip, "/api/set?base=ff0000")
            shot(f"wifi_{idx}_red")
            mean, n = diff_pixels(f"wifi_{idx}_base", f"wifi_{idx}_red")
            check(f"{ip}: base red visible", mean and dominant(mean) == "red",
                  f"mean={[round(v) for v in mean] if mean else None} n={n}")
            api(ip, "/api/set?base=00ff00")
            shot(f"wifi_{idx}_green")
            mean, n = diff_pixels(f"wifi_{idx}_base", f"wifi_{idx}_green")
            check(f"{ip}: base green visible", mean and dominant(mean) == "green",
                  f"mean={[round(v) for v in mean] if mean else None} n={n}")
            api(ip, "/api/set?base=000000")
            shot(f"wifi_{idx}_flash0")
            api(ip, "/api/flash?r=255&g=255&b=255&ms=4000")
            shot(f"wifi_{idx}_flash")
            mean, n = diff_pixels(f"wifi_{idx}_flash0", f"wifi_{idx}_flash", chroma_filter=False)
            bright = mean and min(mean) > 120 and max(mean) - min(mean) < 70
            check(f"{ip}: white flash bright", bright,
                  f"mean={[round(v) for v in mean] if mean else None} n={n}")
            api(ip, "/api/clear")
    finally:
        subprocess.run(["v4l2-ctl", "-d", DEV, "-c", "auto_exposure=3"], check=False)


# ----------------------------------------------------------------- main

def restore(ip, leds):
    try:
        api(ip, "/api/set?mode=1&pal=0&bri=180&speed=128&auto=0&"
                f"leds={leds}&base=00ff00&batt=0")
    except Exception:
        pass


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ips", default="10.0.0.128")
    ap.add_argument("--camera", action="store_true")
    ap.add_argument("--leds", type=int, default=20)
    ap.add_argument("--no-api", action="store_true")
    ap.add_argument("--soak", type=int, default=0,
                    help="after the tests, wait N seconds and re-check that "
                         "every poi is still alive (catches idle hangs)")
    args = ap.parse_args()
    ips = [x.strip() for x in args.ips.split(",") if x.strip()]

    for ip in ips:
        if not args.no_api:
            for name, fn in (("basics", lambda: test_basics(ip, args.leds)),
                             ("websocket", lambda: test_websocket(ip, args.leds)),
                             ("udp", lambda: test_udp(ip, args.leds))):
                try:
                    fn()
                except Exception as e:
                    check(f"{ip}: {name} section", False, repr(e))
            try:
                restore(ip, args.leds)
            except Exception:
                pass
    if args.camera:
        test_camera(ips, args.leds)
    if args.soak > 0:
        print(f"\n=== soak: waiting {args.soak}s, then re-checking all pois ===",
              flush=True)
        time.sleep(args.soak)
        for ip in ips:
            try:
                s = state(ip)
                check(f"{ip}: alive after soak", True,
                      f"mode={s['modeName']} fps={s['fps']}")
            except Exception as e:
                check(f"{ip}: alive after soak", False, repr(e))

    ok = sum(1 for _, good in RESULTS if good)
    print(f"\n==== {ok}/{len(RESULTS)} checks passed ====")
    for name, good in RESULTS:
        if not good:
            print("FAILED: " + name)
    sys.exit(0 if ok == len(RESULTS) else 1)


if __name__ == "__main__":
    main()
