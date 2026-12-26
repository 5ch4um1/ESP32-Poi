#!/usr/bin/env python3
"""BLE endpoint test for Open Pixel Poi firmware vs opp-test.html protocol."""
import asyncio, sys
from bleak import BleakClient, BleakScanner

SVC = "6e400001-b5a3-f393-e0a9-e50e24dcca9e"
CHR_W = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
CHR_R = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"
PREFIX = 0xD0

async def main():
    print("scanning for Open Pixel Poi...")
    dev = await BleakScanner.find_device_by_filter(
        lambda d, adv: (adv.local_name or "").startswith("Open Pixel Poi"), timeout=12)
    if not dev:
        print("FAIL: no device found"); sys.exit(1)
    print("found:", dev.name, dev.address)
    async with BleakClient(dev) as c:
        async def w(data):
            await c.write_gatt_char(CHR_W, bytes(data), response=False)
        async def r():
            await asyncio.sleep(0.3)
            return bytes(await c.read_gatt_char(CHR_R))

        # 1. config
        await w([PREFIX, 23, 0x01])
        cfg = await r()
        print("config:", cfg.hex(), "leds=%d batt=%.2fV storage=%dKB" % (
            cfg[2], (cfg[8] << 8 | cfg[9]) / 100, cfg[10] << 8 | cfg[11]))
        assert cfg[0] == PREFIX and cfg[1] == 23 and cfg[2] == 20, "config mismatch"

        # 2. fw version
        await w([PREFIX, 9])
        fw = await r()
        print("fw:", fw.hex())
        assert fw[:2] == bytes([PREFIX, 0]), "fw mismatch"

        # 3. onboard animations 0-3
        for a in range(4):
            await w([PREFIX, 25, a])
        print("animations 0-3 sent")

        # 4. brightness + speed gear
        await w([PREFIX, 2, 60])
        await w([PREFIX, 18, 2])
        print("brightness+speed sent")

        # 5. upload a gradient pattern to bank1 slot2 (multipart)
        await w([PREFIX, 7, 1])   # bank 1
        await w([PREFIX, 5, 2])   # slot 2
        await asyncio.sleep(0.2)
        h, wdt = 20, 60
        payload = bytearray([h, (wdt >> 8) & 0xFF, wdt & 0xFF])
        for i in range(wdt * h):
            x = i % wdt
            payload += bytes([int(255 * x / wdt), 0, int(255 * (wdt - x) / wdt)])
        payload = bytes(payload)
        CH = 198
        chunks = []
        for a in range(0, len(payload), CH):
            chunks.append(payload[a:a+CH])
        # first chunk prefixed, last chunk terminated
        first = bytes([PREFIX, 4]) + chunks[0]
        middle = chunks[1:-1]
        final = chunks[-1] + bytes([0xD1])
        await w(first)
        for m in middle:
            await w(m); await asyncio.sleep(0.02)
        await w(final)
        print("upload sent: %d bytes payload, %d chunks" % (len(payload), len(chunks)))
        await asyncio.sleep(1.0)

        # 6. stream test: start 300Hz, send 2 packets of red, stop
        await w([PREFIX, 21, 1, 0x2C])  # 300 Hz
        pkt = bytearray([PREFIX, 24])
        for f in range(4):
            for i in range(20):
                pkt += bytes([255, 0, 0])
        await w(pkt)
        await asyncio.sleep(0.2)
        await w(pkt)
        await asyncio.sleep(0.3)
        await w([PREFIX, 22])
        print("stream start/data/stop sent")

        # 7. shuffle toggles + duration
        await w([PREFIX, 6])
        await w([PREFIX, 20, 5])
        await w([PREFIX, 6])
        print("shuffle cmds sent")

    print("ALL BLE ENDPOINT TESTS PASSED")

asyncio.run(main())