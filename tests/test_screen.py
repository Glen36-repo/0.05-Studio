"""The screen itself, used the way Glen would. Needs playwright; skipped without it."""
import time
import pytest
from test_mixer import app, scanned  # noqa: F401

sync = pytest.importorskip("playwright.sync_api")


@pytest.fixture
def page(app):  # noqa: F811
    with sync.sync_playwright() as p:
        b = p.chromium.launch()
        pg = b.new_page(viewport={"width": 1440, "height": 900})
        errors = []
        pg.on("pageerror", lambda e: errors.append(str(e)))
        pg.goto(app.url)
        pg.wait_for_selector(".strip")
        yield pg
        b.close()
        assert not errors


def drag(pg, sel, dy):
    b = pg.locator(sel).first.bounding_box()
    x, y = b["x"] + b["width"] / 2, b["y"] + b["height"] * 0.3
    pg.mouse.move(x, y)
    pg.mouse.down()
    pg.mouse.move(x, y + dy / 2)
    pg.mouse.move(x, y + dy)
    pg.mouse.up()


def test_touching_a_fader_doesnt_jump_it_and_dragging_moves_it(app, page):  # noqa: F811
    app.set(ch1__fader=-10)
    page.wait_for_function("document.querySelector('[data-db=\"ch1/fader\"]').textContent.includes('10.0')")
    drag(page, '[data-fader="ch1/fader"]', 0)
    time.sleep(1.6)                     # moves closer together than this are one undo
    assert app.strip("ch1")["fader"] == -10
    drag(page, '[data-fader="ch1/fader"]', -40)
    assert app.wait(lambda: -8 < app.strip("ch1")["fader"] < 0)
    page.click("#undo")
    assert app.wait(lambda: app.strip("ch1")["fader"] == -10)


def test_lock_stops_everything_but_stop(app, page):  # noqa: F811
    page.click("#sound")
    assert app.wait(lambda: app.state()["sound"])
    page.click("[data-do=lock]")
    drag(page, '[data-fader="ch1/fader"]', -200)
    time.sleep(0.3)
    assert app.strip("ch1")["fader"] == -100
    page.click("[data-do=stop]")
    assert app.wait(lambda: not app.state()["sound"])


def test_add_a_plugin_save_and_switch_scenes(app, page):  # noqa: F811
    page.click('.name[data-rack="ch1"]')
    page.click("[data-do=add]")
    page.fill("dialog input", "kit")
    page.click("dialog [data-plugin]")
    assert app.wait(lambda: len(app.strip("ch1")["plugins"]) == 1)
    page.wait_for_selector(".card .title")
    page.click(".card .switch")
    assert app.wait(lambda: not app.strip("ch1")["plugins"][0]["on"])
    page.click("nav [data-view=Scenes]")
    page.click("[data-do=newScene]")
    page.fill("dialog input", "Full band")
    page.click("dialog .go")
    assert app.wait(lambda: len(app.state()["scenes"]) == 1)
    app.set(ch2__fader=-5)
    page.click("nav [data-view=Mix]")
    page.click("nav [data-view=Scenes]")
    page.wait_for_selector(".moves div")
    page.click("[data-do=goScene]")
    assert app.wait(lambda: app.strip("ch2")["fader"] == -100)


def test_rename_and_repatch(app, page):  # noqa: F811
    page.click("nav [data-view=Setup]")
    page.fill('[data-edit="ch1:name"]', "guest <b>")
    page.keyboard.press("Tab")
    assert app.wait(lambda: app.strip("ch1")["name"] == "GUEST <B>")
    page.select_option('[data-edit="ch1:in"]', "9")
    assert app.wait(lambda: app.strip("ch1")["in"] == 9)
    page.click("nav [data-view=Mix]")
    assert page.locator(".strip .name").first.inner_text() == "GUEST <B>"
