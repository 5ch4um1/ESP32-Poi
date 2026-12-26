#!/usr/bin/env python3
"""Headless UI smoke test for opp-test.html using system Chromium."""
import asyncio, os
from playwright.async_api import async_playwright

URL = os.environ.get("POI_TEST_URL", "https://5ch4um1.es/opp-test.html")
SHOTS = os.environ.get("POI_SHOT_DIR",
                       os.path.join(os.path.dirname(os.path.abspath(__file__)), "shots"))
os.makedirs(SHOTS, exist_ok=True)
CHROMIUM = os.environ.get("POI_CHROMIUM", "/usr/bin/chromium")

async def main():
    errors = []
    async with async_playwright() as p:
        browser = await p.chromium.launch(executable_path=CHROMIUM,
                                          args=["--no-sandbox", "--disable-gpu"])
        page = await browser.new_page(viewport={"width": 390, "height": 844})
        page.on("console", lambda m: errors.append(m.text) if m.type in ("error",) else None)
        page.on("pageerror", lambda e: errors.append(str(e)))
        await page.goto(URL, wait_until="networkidle")
        await page.wait_for_timeout(800)

        # basic sanity: elements exist
        for sel in ["#bottomNav", "#deviceSquadList", "#onboardGrid", "#paletteGrid",
                    "#patternGrid", "#soundGrid", "#motionGrid", "#canvasPreview"]:
            assert await page.locator(sel).count() == 1, f"missing {sel}"

        for tab in ["onboard", "patterns", "sound", "connect"]:
            await page.click(f'#bottomNav button[data-tab="{tab}"]')
            await page.wait_for_timeout(300)
            vis = await page.locator(f"#tab-{tab}.visible").count()
            assert vis == 1, f"tab {tab} not visible"
            await page.screenshot(path=f"{SHOTS}/ui_{tab}.png")

        # palette selection updates state (no BLE needed)
        await page.click('#bottomNav button[data-tab="patterns"]')
        await page.wait_for_timeout(200)
        await page.locator("#paletteGrid button").nth(4).click()
        pal = await page.evaluate("activePalette")
        assert pal == 4, f"activePalette={pal}"
        # pattern switch shows/hides content panels
        await page.locator("#patternGrid button").nth(7).click()  # povText
        disp = await page.evaluate("document.getElementById('tab-povText').style.display")
        assert disp == "block", f"povText panel display={disp}"

        # palette math sanity
        res = await page.evaluate("""(() => {
            activePalette = 0; const native = applyPalette([255,0,0]);
            activePalette = 4; const ocean = applyPalette([255,0,0]);  // Ocean palette on red
            activePalette = 11; const rainbow = applyPalette([0,255,0]);
            activePalette = 0;
            return {native, ocean: ocean.map(Math.round), rainbow: rainbow.map(Math.round)};
        })()""")
        assert res["native"] == [255, 0, 0], res
        print("palette results:", res)

        # bank/slot buttons: tap = select immediately (no dropdown)
        assert await page.locator("#bankRow button").count() == 3
        assert await page.locator("#slotRow button").count() == 5
        await page.click('#bottomNav button[data-tab="onboard"]')
        await page.wait_for_timeout(200)
        await page.locator("#bankRow button").nth(2).click()
        await page.locator("#slotRow button").nth(4).click()
        st = await page.evaluate("[selBank, selSlot]")
        assert st == [2, 4], f"bank/slot state={st}"
        assert await page.evaluate("!!onboardBuffer"), "onboard canvas not seeded"

        # stream banner visible on patterns/sound tabs while stream off
        for tab in ("patterns", "sound"):
            await page.click(f'#bottomNav button[data-tab="{tab}"]')
            await page.wait_for_timeout(150)
            hidden = await page.evaluate("document.getElementById('streamBanner').hidden")
            assert not hidden, f"banner hidden on {tab} tab while stream off"
        assert await page.locator("#btnStartSound").count() == 1
        # banner must NOT show on non-stream tabs
        for tab in ("connect", "onboard"):
            await page.click(f'#bottomNav button[data-tab="{tab}"]')
            await page.wait_for_timeout(150)
            hidden = await page.evaluate("document.getElementById('streamBanner').hidden")
            assert hidden, f"banner visible on {tab} tab"

        # stream brightness: 0-80% linear, capped like onboard
        br0 = await page.evaluate("renderBrightness")
        assert abs(br0 - 0.8) < 1e-6, f"initial stream brightness={br0}"
        br1 = await page.evaluate("(() => { const s = document.getElementById('brightness'); s.value = 100; onBrightness(s); return renderBrightness; })()")
        assert abs(br1 - 0.8) < 1e-6, f"clamp failed: {br1}"
        br2 = await page.evaluate("(() => { const s = document.getElementById('brightness'); s.value = 40; onBrightness(s); return renderBrightness; })()")
        assert abs(br2 - 0.4) < 1e-6, f"linear map failed: {br2}"

        # Web Bluetooth absence should be handled gracefully
        has_bt = await page.evaluate("!!navigator.bluetooth")
        print("navigator.bluetooth present:", has_bt)

        await browser.close()
    real_errors = [e for e in errors if "bluetooth" not in e.lower()]
    print("console/page errors:", real_errors if real_errors else "none")
    print("UI TEST PASSED" if not real_errors else "UI TEST: see errors above")

asyncio.run(main())