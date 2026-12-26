#!/usr/bin/env python3
"""Compatibility test: speak the ORIGINAL Open Pixel Poi app wire format
(D0 ... D1 framed requests, [D0][len16][code..][D1] framed responses)
against our firmware and verify the original app's parsing rules accept it."""
import asyncio, sys
from bleak import BleakClient, BleakScanner

SVC = "6e400001-b5a3-f393-e0a9-e50e24dcca9e"
CHR_W = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
CHR_R = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"
OK = bytes([0xD0, 0x00, 0x05, 0x00, 0xD1])
ERR = bytes([0xD0, 0x00, 0x05, 0x01, 0xD1])
fails = []

def check(name, got, want):
    ok = (bool(got) == want) if isinstance(want, bool) else (bytes(got) == want)
    print(("PASS" if ok else "FAIL"), name, "->", bytes(got).hex(" "))
    if not ok:
        fails.append(name)

async def main():
    dev = await BleakScanner.find_device_by_filter(
        lambda d, adv: (adv.local_name or "").startswith("Open Pixel Poi"), timeout=12)
    if not dev:
        print("FAIL: no device"); sys.exit(1)
    async with BleakClient(dev) as c:
        async def req(msg):  # original app framing: D0 + message + D1
            await c.write_gatt_char(CHR_W, bytes([0xD0]) + bytes(msg) + bytes([0xD1]), response=False)
            await asyncio.sleep(0.3)
            return await c.read_gatt_char(CHR_R)

        # 1. FW version: original app requires version byte == 2
        fw = await req([9, 0])
        check("fw_version", fw, bytes([0xD0, 0x00, 0x06, 0x09, 0x02, 0xD1]))

        # 2. brightness -> success
        check("brightness", await req([2, 60]), OK)

        # 3. speed (16-bit) -> success
        check("speed16", await req([3, 0, 100]), OK)

        # 4. brightness option gear -> success; out of range -> error
        check("bright_opt", await req([16, 2]), OK)
        check("bright_opt_oob", await req([16, 9]), ERR)

        # 5. brightness options array (9 bytes) -> success
        check("bright_opts", await req([17, 10, 40, 50, 60, 80, 100]), OK)

        # 6. speed option -> success; oob -> error
        check("speed_opt", await req([18, 3]), OK)
        check("speed_opt_oob", await req([18, 7]), ERR)

        # 7. speed options array (15 bytes) -> success
        check("speed_opts", await req([19, 0, 1, 0, 10, 0, 50, 0, 100, 0, 230, 0, 255]), OK)

        # 8. slot/bank/pattern_all/bank_all -> success
        check("slot", await req([5, 1]), OK)
        check("bank", await req([7, 0]), OK)
        check("pattern_all", await req([6]), OK)
        check("bank_all", await req([8]), OK)

        # 9. single-packet pattern (original format h=1 cnt=2) -> success
        check("pattern_1pkt", await req([4, 1, 0, 2, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00]), OK)

        # 10. unknown code -> error
        check("unknown", await req([99]), ERR)

        # 11. device name change -> success, original appends " Pixel Poi"
        check("devname", await req([13] + list(bytes("MyPoi", "ascii"))), OK)
        await asyncio.sleep(0.5)
        dev2 = await BleakScanner.find_device_by_filter(
            lambda d, adv: (adv.local_name or "").startswith("MyPoi Pixel Poi"), timeout=6)
        print("renamed adv:", dev2.name if dev2 else "(not seen)")
        if not dev2:
            fails.append("rename_adv")
        # restore original name ("Open" + suffix = "Open Pixel Poi")
        target = dev2 if dev2 else dev
        async with BleakClient(target) as c2:
            await c2.write_gatt_char(CHR_W, bytes([0xD0, 13]) + bytes("Open", "ascii") + bytes([0xD1]), response=False)
            await asyncio.sleep(0.5)

    # 12. our web app's config request must still work (unframed, 12-byte reply)
    # (fresh connection: the rename test's second client displaced the first;
    #  give the device a moment to settle after the rename/adv restart)
    await asyncio.sleep(1.0)
    async with BleakClient(dev) as c:
        await c.write_gatt_char(CHR_W, bytes([0xD0, 23, 0x01]), response=False)
        await asyncio.sleep(0.3)
        cfg = await c.read_gatt_char(CHR_R)
        print("raw config bytes:", bytes(cfg).hex(" "))
        check("oppstream_config", cfg[:2] == bytes([0xD0, 23]) and cfg[2] == 20, True)

    print("FAILS:", fails if fails else "none")
    sys.exit(1 if fails else 0)

asyncio.run(main())