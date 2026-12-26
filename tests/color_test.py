#!/usr/bin/env python3
"""Color test: connect to ALL advertising Open Pixel Poi devices, set the whole
strip to solid red / green / blue via the streaming protocol, take a webcam
screenshot for each color and verify the LED glow region actually shows that
color (diff against a dark baseline so scene objects can't fake the result)."""
import asyncio, os, subprocess, sys, time
from bleak import BleakClient, BleakScanner
from PIL import Image

W = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
PREFIX = 0xD0
CC_START_STREAM, CC_STOP_STREAM, CC_STREAM_DATA = 21, 22, 24
CC_SET_BRIGHTNESS = 2
PIXELS, HZ = 20, 200
SHOT_DIR = os.environ.get(
    "POI_SHOT_DIR",
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "shots"))
DEV = os.environ.get("POI_CAM_DEV", "/dev/video0")
os.makedirs(SHOT_DIR, exist_ok=True)
COLORS = [("red", (255, 0, 0)), ("green", (0, 255, 0)), ("blue", (0, 0, 255))]
# streamed frames are raw RGB (firmware brightness does NOT apply to streaming),
# so scale here to avoid blowing out the camera
SCALE = 0.35

def screenshot(name):
    time.sleep(2.0)  # let the camera settle
    out = f"{SHOT_DIR}/color_{name}.jpg"
    subprocess.run(["ffmpeg", "-y", "-hide_banner", "-loglevel", "error",
                    "-f", "v4l2", "-input_format", "mjpeg", "-video_size", "640x480",
                    "-i", DEV, "-frames:v", "1", out], check=True)
    return out

def analyze(base_path, color_path):
    """Return (dominant_channel, mean_rgb, n_pixels) of the changed region."""
    a = Image.open(base_path).convert("RGB")
    b = Image.open(color_path).convert("RGB")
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
            # changed by the LEDs AND saturated (glow): excludes exposure drift
            # on white fabric and clipped/blown-out highlights
            if d > 90 and chroma > 50 and lo < 240:
                tot[0] += r2; tot[1] += g2; tot[2] += b2
                n += 1
    if n < 20:
        return None, None, n
    mean = [t / n for t in tot]
    dom = max(range(3), key=lambda i: mean[i])
    return dom, mean, n

def dominant_ok(dom, mean, expected_idx):
    # dominant channel must clearly beat the others
    others = [m for i, m in enumerate(mean) if i != expected_idx]
    return dom == expected_idx and mean[expected_idx] > 1.15 * max(others)

async def main():
    print("scanning for Open Pixel Poi devices...")
    found = await BleakScanner.discover(timeout=12)
    def dev_name(d):
        return getattr(d, "local_name", None) or getattr(d, "name", None) or ""
    devs = [d for d in found if dev_name(d).startswith("Open Pixel Poi")]
    if not devs:
        print("FAIL: no POI advertising"); sys.exit(1)
    print("found", len(devs), "POI:", [d.name for d in devs])

    clients = []
    for d in devs:
        try:
            c = BleakClient(d)
            await c.connect()
            clients.append(c)
        except Exception as e:
            print(f"WARN: could not connect to {d.name}: {e}")
    if not clients:
        print("FAIL: no connection"); sys.exit(1)

    async def w_all(msg):
        for c in clients:
            await c.write_gatt_char(W, bytes(msg), response=False)

    async def brightness(v):
        await w_all([PREFIX, CC_SET_BRIGHTNESS, v])

    try:
        # baseline: LEDs dark
        await w_all([PREFIX, CC_STOP_STREAM])
        await asyncio.sleep(0.3)
        await brightness(0)
        base = screenshot("base")

        # one solid-color packet: 4 frames of PIXELS pixels
        pkt = bytearray([PREFIX, CC_STREAM_DATA])
        for f in range(4):
            for i in range(PIXELS):
                pkt += bytes((0, 0, 0))  # placeholder, filled per color
        for name, rgb in COLORS:
            rgb_s = tuple(int(c * SCALE) for c in rgb)
            pkt = bytearray([PREFIX, CC_STREAM_DATA])
            for f in range(4):
                for i in range(PIXELS):
                    pkt += bytes(rgb_s)
            await brightness(200)
            for c in clients:
                await c.write_gatt_char(W, bytes([PREFIX, CC_START_STREAM, (HZ >> 8) & 0xFF, HZ & 0xFF]), response=False)
            await asyncio.sleep(0.2)
            await w_all(pkt)
            await asyncio.sleep(0.3)
            await w_all(pkt)  # a second packet so the buffer definitely has frames
            path = screenshot(name)
            dom, mean, n = analyze(base, path)
            exp = {"red": 0, "green": 1, "blue": 2}[name]
            if dom is None:
                print(f"FAIL {name}: no LED change detected (n={n})")
                continue
            ok = dominant_ok(dom, mean, exp)
            print(("PASS" if ok else "FAIL"), name,
                  f"dominant={['r','g','b'][dom]} mean={[round(m) for m in mean]} pixels={n}")
    finally:
        await w_all([PREFIX, CC_STOP_STREAM])
        await brightness(60)
        for c in clients:
            await c.disconnect()

if __name__ == "__main__":
    asyncio.run(main())