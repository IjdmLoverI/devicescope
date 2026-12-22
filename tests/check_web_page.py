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


ACCENT = """() => {
  const canvas = document.getElementById('graph');
  const data = canvas.getContext('2d').getImageData(0, 0, canvas.width, canvas.height).data;
  const text = getComputedStyle(document.documentElement).getPropertyValue('--accent').trim();
  const [r, g, b] = [1, 3, 5].map((i) => parseInt(text.slice(i, i + 2), 16));
  let count = 0;
  for (let i = 0; i < data.length; i += 4) {
    count += data[i] === r && data[i + 1] === g && data[i + 2] === b && data[i + 3] === 255;
  }
  return count;
}"""


def state_of(points, **changes):
    """What the program sends, with the graph that a test needs."""
    field = {"en": "Level", "uk": "Рівень", "unit": {"en": "m", "uk": "м"}, "decimals": 1,
             "value": 20.0, "limit": 0}
    state = {"state": "connected", "device": {"en": "Tank", "uk": "Бак"}, "good": 1, "broken": 0,
             "lost": 0, "rate": 0.2, "fields": [field],
             "graph": {"field": 0, "points": [[ago, value, value] for ago, value in points]}}
    state.update(changes)
    return {name: value for name, value in state.items() if value is not None or name == "lost"}


def check_drawing(browser):
    """States that the simulator never gives, shown by the page itself."""
    page = browser.new_page(viewport={"width": 768, "height": 780}, locale="en-US")
    page.goto(address)
    page.wait_for_selector(".card")
    page.evaluate("() => { socket.onmessage = () => { heard = Date.now(); }; }")

    slow = [(ago, 20 + ago % 10 / 10) for ago in range(55, 0, -5)]
    page.evaluate("(s) => render(s)", state_of(slow))
    drawn = page.evaluate(ACCENT)
    assert drawn > 200, f"a device that sends every 5 s has no line: {drawn}"
    page.evaluate("(s) => render(s)", state_of([(30, 20.0)]))
    drawn = page.evaluate(ACCENT)
    assert drawn > 5, f"a single packet has no dot: {drawn}"
    fast = [(60 - i / 10, 20.0) for i in range(300)]
    page.evaluate("(s) => render(s)", state_of([*fast, (20, 21.0), (10, 21.0)]))
    assert page.locator("#graphTitle").inner_text() == "Level, m · last minute"

    # A device without a graph: nothing of the one before may stay.
    page.evaluate("(s) => render(s)", state_of([], graph=None, lost=None))
    assert page.evaluate(ACCENT) == 0, "the old line is still there"
    assert page.locator("#graphTitle").inner_text() == "", "the old title is still there"
    assert page.locator(".card").get_attribute("aria-pressed") == "false"
    assert "lost — ·" in page.locator("#counters").inner_text(), "an unknown loss is not zero"
    page.close()


def check_silence(browser):
    """The connection dies without an error, as with a computer that fell asleep."""
    page = browser.new_page(viewport={"width": 390, "height": 780}, locale="en-US")
    link = {"dead": False}

    def between(viewer):
        server = viewer.connect_to_server()
        server.on_message(lambda text: None if link["dead"] else viewer.send(text))
        viewer.on_message(lambda text: server.send(text))

    page.route_web_socket("**/ws", between)
    page.goto(address)
    page.wait_for_selector("#mark.good")
    link["dead"] = True
    page.wait_for_function("() => document.getElementById('state').textContent === "
                           "'No connection to the program'", timeout=10000)
    assert page.locator("#mark").get_attribute("class") == "warning"
    page.wait_for_timeout(7000)  # it tries again and must not say "connected" too early
    assert page.locator("#state").inner_text() == "No connection to the program"
    link["dead"] = False
    page.wait_for_selector("#mark.good", timeout=30000)
    page.close()


def check_login(browser):
    """The program is gone while the form waits for the code."""
    page = browser.new_page(viewport={"width": 390, "height": 780}, locale="en-US",
                            color_scheme="dark")
    page.route("**/session", lambda route: route.fulfill(json={"allowed": False, "full": False}))
    page.route("**/login", lambda route: route.abort())
    page.goto(address)
    page.wait_for_selector("#login")
    page.screenshot(path=pictures / "web-login-dark.png")
    page.fill("#code", "abcd2345")
    page.click("#enter")
    page.wait_for_function("() => document.getElementById('loginError').textContent === "
                           "'No connection to the program'", timeout=10000)
    page.close()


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
    check_drawing(browser)
    check_silence(browser)
    check_login(browser)
    browser.close()
print("The page is correct at all widths")
