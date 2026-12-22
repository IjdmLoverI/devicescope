"""Opens the web view in Chromium at several widths and in both languages and checks what a person
would see: values that change, a drawn graph, and nothing cut off or hanging over the edge."""

import pathlib
import sys
import time

from playwright.sync_api import sync_playwright

address, pictures = sys.argv[1], pathlib.Path(sys.argv[2])
pictures.mkdir(exist_ok=True)

DRAWN = """() => {
  const canvas = document.getElementById('graph');
  const data = canvas.getContext('2d').getImageData(0, 0, canvas.width, canvas.height).data;
  let count = 0;
  for (let i = 3; i < data.length; i += 4) count += data[i] > 200;
  return count;
}"""
CUT = """() => [...document.querySelectorAll('h1, span, p, button, figcaption')]
  .filter((e) => e.offsetParent && e.textContent.trim())
  .filter((e) => e.scrollWidth > e.clientWidth + 1 && getComputedStyle(e).display !== 'inline')
  .map((e) => e.className + ': ' + e.textContent)"""

with sync_playwright() as play:
    browser = play.chromium.launch()
    for language, title in (("en-US", "Temperature"), ("uk-UA", "Температура")):
        for width in (320, 390, 768, 1280):
            page = browser.new_page(
                viewport={"width": width, "height": 780}, locale=language,
                color_scheme="dark" if width == 390 else "light")
            errors = []
            page.on("pageerror", lambda error: errors.append(str(error)))
            page.on("console", lambda m: errors.append(m.text) if m.type == "error" else None)
            for attempt in range(60):  # the program may still be starting
                try:
                    page.goto(address)
                    break
                except Exception:
                    if attempt == 59:
                        raise
                    time.sleep(0.5)
            page.wait_for_selector(".card")
            cards = page.locator(".card")
            assert cards.count() == 6, cards.count()
            assert title in cards.nth(1).inner_text(), cards.nth(1).inner_text()
            number = cards.nth(0).inner_text()
            page.wait_for_function("(old) => document.querySelector('.card').innerText !== old",
                                   arg=number)
            cards.nth(2).click()
            page.wait_for_selector(".card:nth-child(3)[aria-pressed=true]")
            page.wait_for_timeout(300)
            drawn = page.evaluate(DRAWN)
            assert drawn > 200, f"the graph is empty: {drawn}"
            sizes = page.evaluate("[document.documentElement.scrollWidth, innerWidth]")
            assert sizes[0] <= sizes[1], f"{width}: the page is wider than the screen {sizes}"
            cut = page.evaluate(CUT)
            assert not cut, f"{width}: {cut}"
            assert not errors, errors
            page.screenshot(path=pictures / f"web-{language[:2]}-{width}.png")
            page.close()
    browser.close()
print("The page is correct at all widths")
