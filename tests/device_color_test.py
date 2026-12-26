#!/usr/bin/env python3
"""Per-device color verification.

For each POI:
  - the OTHER POI is blacked out first (kept in streaming mode with black
    frames so its LEDs stay dark for the whole test)
  - the tested POI shows black / red / green solid frames
  - each shot is diffed against the tested POI's own black baseline so
    ambient scene colors cannot fake a result
Camera exposure is locked manually for consistent frames and restored after.
"""
import asyncio, os, subprocess, sys, time
from bleak import BleakClient, BleakScanner
from PIL import Image

W = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
PIXELS = 20
SHOT_DIR = os.environ.get(
    "POI_SHOT_DIR",
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "shots"))
DEV = os.environ.get("POI_CAM_DEV", "/dev/video0")
os.makedirs(SHOT_DIR, exist_ok=True)

def solid(color):
    pkt = bytearray([0xD0, 24])
    for _ in range(4):
        for _ in range(PIXELS):
            pkt += bytes(color)
    return bytes(pkt)

def shot(name):
    time.sleep(1.2)  # camera settle
    subprocess.run(["ffmpeg", "-y", "-hide_banner", "-loglevel", "error",
                    "-f", "v4l2", "-input_format", "mjpeg", "-video_size", "640x480",
                    "-i", DEV, "-frames:v", "1",
                    f"{SHOT_DIR}/{name}.jpg"], check=True)

def diff_hue(base_name, test_name):
    """Dominant hue of pixels that changed (and are saturated) vs baseline."""
    a = Image.open(f"{SHOT_DIR}/{base_name}.jpg").convert("RGB")
    b = Image.open(f"{SHOT_DIR}/{test_name}.jpg").convert("RGB")
    if a.size != b.size:
        b = b.resize(a.size)
    pa, pb = a.load(), b.load()
    w, h = a.size
    tot = [0, 0, 0]; n = 0
    for y in range(0, h, 2):
        for x in range(0, w, 2):
            r1, g1, b1 = pa[x, y]; r2, g2, b2 = pb[x, y]
            d = abs(r1 - r2) + abs(g1 - g2) + abs(b1 - b2)
            lo = min(r2, g2, b2)
            chroma = max(r2, g2, b2) - lo
            if d > 90 and chroma > 50 and lo < 240:
                tot[0] += r2; tot[1] += g2; tot[2] += b2; n += 1
    if n < 20:
        return None, None, n
    mean = [t / n for t in tot]
    return ["red", "green", "blue"][mean.index(max(mean))], [round(v) for v in mean], n

async def connect(d):
    c = BleakClient(d)
    await c.connect()
    return c

async def start_and_feed(c, color):
    await c.write_gatt_char(W, bytes([0xD0, 21, 0, 200]), response=False)
    await asyncio.sleep(0.15)
    await c.write_gatt_char(W, solid(color), response=False)
    await asyncio.sleep(0.25)
    await c.write_gatt_char(W, solid(color), response=False)

async def black_out(c):
    """Keep this POI dark: brightness 0 + stop stream (pattern mode at
    brightness 0 renders nothing)."""
    await c.write_gatt_char(W, bytes([0xD0, 2, 0]), response=False)  # brightness 0
    await asyncio.sleep(0.1)
    await c.write_gatt_char(W, bytes([0xD0, 22]), response=False)    # stop stream
    await asyncio.sleep(0.2)

async def main():
    subprocess.run(["v4l2-ctl", "-d", DEV, "-c", "auto_exposure=1",
                    "-c", "exposure_time_absolute=150"], check=True)
    found = await BleakScanner.discover(timeout=12)
    pois = [d for d in found if (getattr(d, "local_name", None) or getattr(d, "name", None) or "").startswith("Open Pixel Poi")]
    if len(pois) < 2:
        print("need 2 POIs, found", len(pois)); sys.exit(1)
    try:
        for i, dev in enumerate(pois):
            others = [pois[j] for j in range(len(pois)) if j != i]
            # silence every other POI for the whole test
            for o in others:
                co = await connect(o)
                await black_out(co)
                await co.disconnect()
            c = await connect(dev)
            print(f"--- device {i} {dev.address}: other POI(s) blacked out ---")
            await start_and_feed(c, (0, 0, 0))
            shot(f"dev{i}_black")
            await start_and_feed(c, (89, 0, 0))
            shot(f"dev{i}_red")
            await start_and_feed(c, (0, 89, 0))
            shot(f"dev{i}_green")
            for label, want in (("red", "red"), ("green", "green")):
                got, mean, n = diff_hue(f"dev{i}_black", f"dev{i}_{label}")
                ok = got == want
                print(("PASS" if ok else "FAIL"), f"dev{i} sent {label}:", got, mean, f"pixels={n}")
            await c.disconnect()  # leave it holding green; next loop blacks it out
        # final: return both to onboard mode with a sane brightness
        for d in pois:
            cd = await connect(d)
            await cd.write_gatt_char(W, bytes([0xD0, 22]), response=False)
            await cd.write_gatt_char(W, bytes([0xD0, 2, 60]), response=False)
            await cd.disconnect()
    finally:
        subprocess.run(["v4l2-ctl", "-d", DEV, "-c", "auto_exposure=3"], check=True)

asyncio.run(main())