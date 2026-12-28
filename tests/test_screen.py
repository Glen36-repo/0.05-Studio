"""The screen itself, used the way Glen would. Needs playwright; skipped without it."""
import os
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


def test_the_round_pan_turns_both_ways_and_the_fonts_are_ours(app, page):  # noqa: F811
    b = page.locator('[data-pan="ch1"]').bounding_box()
    x, y = b["x"] + b["width"] / 2, b["y"] + b["height"] / 2
    for dx, dy, way in ((40, 0, 1), (-80, 0, -1), (0, -80, 1)):
        was = app.strip("ch1")["pan"]
        page.mouse.move(x, y)
        page.mouse.down()
        page.mouse.move(x + dx / 2, y + dy / 2)
        page.mouse.move(x + dx, y + dy)
        page.mouse.up()
        assert app.wait(lambda: (app.strip("ch1")["pan"] - was) * way > 0.3)
    page.locator('[data-pan="ch1"]').dblclick()
    assert app.wait(lambda: app.strip("ch1")["pan"] == 0)
    assert page.evaluate("document.fonts.ready.then(() => [...document.fonts].filter((f) => f.status === 'loaded').length)") == 2


def test_mutes_and_names_fit_in_a_short_window(app, page):  # noqa: F811
    page.set_viewport_size({"width": 1440, "height": 640})
    assert page.evaluate("""[...document.querySelectorAll('.strip')].every((s) => { const b = s.closest('.strips').getBoundingClientRect(), n = s.querySelector('.name').getBoundingClientRect(), m = s.querySelector('.mute').getBoundingClientRect(); return n.bottom <= b.bottom && m.bottom <= n.top; })""")


def test_the_bar_along_the_top_counts_a_gap_and_resets(app, page):  # noqa: F811
    page.wait_for_function("/^\\d+%$/.test(document.querySelector('#hloadn').textContent) && /^\\d+%$/.test(document.querySelector('#hcpun').textContent)")
    time.sleep(1.5)
    app.ok("clearLate")
    off = app.data / "card-off"
    off.write_text("")
    time.sleep(1)
    off.unlink()
    assert app.wait(lambda: app.meters()["lostIn"] >= 1 and app.meters()["lostOut"] >= 1)
    page.wait_for_selector("#hin.some")
    page.click("[data-do=lock]")
    page.wait_for_selector("body.locked")
    page.click("#health [data-do=clearLate]")                     # Reset works when it's locked: it doesn't touch the mix
    page.wait_for_selector("#hin:not(.some)")
    assert app.meters()["lostIn"] == 0 and app.meters()["cpu"] >= 0 and 0 < app.meters()["memory"] <= 100
    for wide in (1100, 1440, 1920):
        page.set_viewport_size({"width": wide, "height": 900})
        assert page.evaluate("document.querySelector('#health').scrollWidth <= innerWidth")


def test_lock_stops_everything_but_stop(app, page):  # noqa: F811
    page.click("#sound")
    assert app.wait(lambda: app.state()["sound"])
    page.click("[data-do=lock]")
    page.wait_for_selector("body.locked")
    drag(page, '[data-fader="ch1/fader"]', -200)
    time.sleep(0.3)
    assert app.strip("ch1")["fader"] == -100
    page.click("[data-do=stop]")
    assert app.wait(lambda: not app.state()["sound"])


def test_a_level_box_can_be_cancelled_while_its_empty(app, page):  # noqa: F811
    app.set(ch1__fader=-100)
    page.wait_for_function("document.querySelector('[data-db=\"ch1/fader\"]').textContent.includes('Off')")
    for way in (lambda: page.click("dialog button:text-is('Cancel')"), lambda: page.keyboard.press("Escape")):
        page.click('[data-type="ch1/fader"]')
        assert page.input_value("dialog input") == ""
        way()
        page.wait_for_selector("dialog", state="hidden", timeout=3000)
    assert app.strip("ch1")["fader"] == -100
    page.click('[data-type="ch1/fader"]')
    page.fill("dialog input", "-6")
    page.click("dialog .go")
    assert app.wait(lambda: app.strip("ch1")["fader"] == -6)


def test_the_names_under_the_outputs_mute_them_one_at_a_time(app, page):  # noqa: F811
    first = app.state()["mixes"][0]["id"]
    muted = lambda: [x["id"] for x in [*app.state()["mixes"], app.state()["main"]] if x["mute"]]  # noqa: E731
    colour = lambda i: page.locator(f'.outs [data-flip="{i}/mute"]').evaluate("e => getComputedStyle(e).backgroundImage + getComputedStyle(e).backgroundColor")  # noqa: E731
    plain = colour("main")
    page.click('.outs [data-flip="main/mute"]')
    assert app.wait(lambda: muted() == ["main"])
    page.wait_for_selector('.outs [data-flip="main/mute"][aria-pressed=true]')
    red = colour("main")
    assert red != plain and colour(first) != red
    page.click(f'.outs [data-flip="{first}/mute"]')
    assert app.wait(lambda: muted() == [first, "main"])
    page.click('.outs [data-flip="main/mute"]')
    assert app.wait(lambda: muted() == [first])
    page.click("#undo")
    assert app.wait(lambda: muted() == [first, "main"])


def test_ctrl_and_click_sets_a_fader_to_0_and_a_pan_to_the_centre(app, page):  # noqa: F811
    app.set(ch1__fader=-100, ch1__pan=0.6, main__fader=-20)
    page.wait_for_function("document.querySelector('[data-db=\"main/fader\"]').textContent.includes('20')")
    page.click('[data-fader="ch1/fader"]', modifiers=["Control"])
    assert app.wait(lambda: app.strip("ch1")["fader"] == 0)
    page.click('[data-fader="main/fader"]', modifiers=["Control"])
    assert app.wait(lambda: app.state()["main"]["fader"] == 0)
    page.click('[data-pan="ch1"]', modifiers=["Control"])
    assert app.wait(lambda: app.strip("ch1")["pan"] == 0)
    page.click("nav [data-view=Monitors]")
    page.click('[data-fader="ch1/send/0"]', modifiers=["Control"])
    assert app.wait(lambda: app.strip("ch1")["sends"][0] == 0)
    page.click("#undo")
    assert app.wait(lambda: app.strip("ch1")["sends"][0] == -100)
    app.do("lock", on=True)
    page.wait_for_function("locked === true")
    page.click('[data-fader="ch2/send/0"]', modifiers=["Control"], force=True)
    time.sleep(0.5)
    assert app.strip("ch2")["sends"][0] == -100


def test_a_plugins_light_on_mix_switches_it_off_and_on(app, page):  # noqa: F811
    page.click('.name[data-rack="ch1"]')
    page.click("[data-do=add]")
    page.fill("dialog input", "kit")
    page.click("dialog [data-plugin]")
    assert app.wait(lambda: len(app.strip("ch1")["plugins"]) == 1)
    was = app.strip("ch1")["plugins"][0]
    page.click("nav [data-view=Mix]")
    for on in (False, True):
        page.click(".plug .light")
        assert app.wait(lambda: app.strip("ch1")["plugins"][0]["on"] is on)
        page.wait_for_selector(f".plug .light[aria-checked={str(on).lower()}]")
    now = app.strip("ch1")["plugins"]
    assert len(now) == 1 and now[0]["id"] == was["id"]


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


def test_soundcheck_from_the_auto_button(app, page):  # noqa: F811
    page.click("#autobtn")
    page.click("[data-do=bringUp]")
    page.click("dialog .go")
    assert app.wait(lambda: app.strip("ch1")["fader"] == -12)
    page.click('[data-pickmode="1"]')
    page.click("[data-do=startCheck]")
    page.wait_for_selector("#cprompt h2")
    assert page.locator("#cprompt h2").inner_text() == "DRUMS"
    page.click('[data-press="skip"]')
    page.wait_for_function("document.querySelector('#cprompt h2').textContent === 'BASS'")
    page.click('[data-card="ch4"]')
    assert app.wait(lambda: app.meters()["check"]["cards"][3]["state"] == "skipped")
    page.click('[data-press="lock"]')
    page.wait_for_function("document.querySelector('#cprompt h2').textContent === 'LOCKED'")
    page.click("[data-do=closeCheck]")
    page.wait_for_selector("[data-do=learn]")


def test_what_it_learned_can_be_seen_and_touched_up(app, page):  # noqa: F811
    from test_mixer import UP
    m = app.state()["mixes"][0]
    app.set(**UP, ch1__send__0=-8, ch6__send__0=-14)
    assert app.wait(lambda: app.do("learn")["ok"], 40)
    page.click("[data-view=Soundcheck]")
    page.wait_for_selector(f"text=As learned: {m['name']}.")
    sends = lambda: app.state()["learned"]["mon"].get(m["id"], {}).get("sends", {})  # noqa: E731
    page.click(f"[data-learntab={m['id']}]")
    page.click("[data-lsend=ch6][data-by='1']")
    assert app.wait(lambda: sends()["ch6"]["send"] == -13.5)
    page.click("[data-unsend=ch6]")
    assert app.wait(lambda: sends()["ch6"]["send"] == -14)
    page.wait_for_selector("[data-unsend]", state="detached")
    page.click("[data-lsend=ch3][data-by='1']")                     # one that was off starts well down
    assert app.wait(lambda: sends()["ch3"]["send"] == -30)
    if os.environ.get("SHOTS"):
        page.wait_for_timeout(500)
        page.screenshot(path=os.environ["SHOTS"] + "/studio-monitor.png")
        page.click("[data-learntab='']")
        page.click("[data-target=ch3][data-by='1']")
        page.wait_for_selector("[data-unlearn=ch3]")
        page.screenshot(path=os.environ["SHOTS"] + "/studio-pa.png")
        page.click(f"[data-learntab={m['id']}]")
    page.click("[data-do=forgetMix]")
    assert app.wait(lambda: sends() == {})
    page.wait_for_selector("text=Nothing learned for this speaker yet")


def test_split_and_a_big_knob(app, page):  # noqa: F811
    r = app.ok("addPlugin", id="ch6", plugin=app.plugin("Test Kit"))
    page.click('.name[data-rack="ch6"]')
    page.click("[data-do=split]")
    page.wait_for_selector(".split")
    page.click('.card [data-do=movePlugin][data-by="1"]')
    page.wait_for_selector(".lanerow")
    assert app.strip("ch6")["plugins"][0]["lane"] == 1
    page.click('[data-freq="1"]')
    assert app.wait(lambda: app.strip("ch6")["split"]["freq"])
    page.click('[data-editknob="0"]')
    page.fill("dialog input[type=text]", "boom")
    app.ok("turn", id=r["slot"], index=1, to=0.4)
    page.wait_for_selector("#kadd:not([disabled])")
    page.click("#kadd")
    assert app.wait(lambda: len(app.strip("ch6")["knobs"][0]["targets"]) == 1)
    assert app.strip("ch6")["knobs"][0]["name"].upper() == "BOOM"
    page.click("dialog [data-close]")
    page.wait_for_selector('.knob[data-knob="ch6/knob/0"]')
    drag(page, '.knob[data-knob="ch6/knob/0"]', -60)
    assert app.wait(lambda: app.strip("ch6")["knobs"][0]["value"] > 0.6)


def test_a_phone_moves_only_its_own_monitor(app, page):  # noqa: F811
    page.click("nav [data-view=Monitors]")
    page.click("[data-do=phones]")
    page.wait_for_selector(".qr svg")
    url = next(t for t in page.locator("dialog span.soft").all_inner_texts() if t.startswith("http"))
    key = url.split("#")[1]
    ph = page.context.browser.new_page(viewport={"width": 390, "height": 844})
    ph.goto(f"http://127.0.0.1:{app.state()['phones']}/#{key}")
    ph.wait_for_selector('.s[data-id="ch6"]')
    b = ph.locator('.s[data-id="ch6"] i').bounding_box()
    ph.mouse.move(b["x"] + 5, b["y"] + 5)
    ph.mouse.down()
    ph.mouse.move(b["x"] + 40, b["y"] + 5)
    ph.mouse.move(b["x"] + 200, b["y"] + 5)
    ph.mouse.up()
    assert app.wait(lambda: app.strip("ch6")["sends"][0] > -40)
    assert app.strip("ch6")["sends"][1] == -100
    page.click("[data-off2]")
    ph.wait_for_function("document.querySelector('#msg').textContent.includes('reach')", timeout=15000)


def test_the_scroll_wheel_moves_what_its_over(app, page):  # noqa: F811
    app.set(ch1__fader=-10, ch2__fader=-10)
    page.wait_for_function("document.querySelector('[data-db=\"ch2/fader\"]').textContent.includes('10.0')")

    def over(sel, clicks, dy=-100):
        page.mouse.move(5, 300)
        time.sleep(0.4)
        page.locator(sel).first.hover()
        for _ in range(clicks):
            page.mouse.wheel(0, dy)
        time.sleep(0.6)

    over('[data-fader="ch1/fader"]', 4)
    assert app.strip("ch1")["fader"] == -8 and app.strip("ch2")["fader"] == -10
    over('[data-fader="ch1/fader"]', 2, 100)
    assert app.strip("ch1")["fader"] == -9
    over('[data-fader="ch1/fader"]', 10, -10)           # a trackpad: ten little ones make a click
    assert app.strip("ch1")["fader"] == -8.5
    page.keyboard.down("Shift")
    over('[data-fader="ch1/fader"]', 3)
    page.keyboard.up("Shift")
    assert app.strip("ch1")["fader"] == pytest.approx(-8.2)
    over('[data-fader="ch3/fader"]', 1)                 # from off it comes in quietly
    assert app.strip("ch3")["fader"] == -40
    over('[data-fader="ch3/fader"]', 1, 100)
    assert app.strip("ch3")["fader"] == -100
    over('[data-fader="ch2/fader"]', 60)
    assert app.strip("ch2")["fader"] == 10
    over('[data-pan="ch1"]', 2)
    assert app.strip("ch1")["pan"] == pytest.approx(0.1)
    page.click("[data-do=lock]")
    page.wait_for_selector("body.locked")
    page.mouse.move(*[v + 60 for v in (page.locator('[data-fader="ch1/fader"]').bounding_box()[k] for k in "xy")])
    page.mouse.wheel(0, -100)
    time.sleep(0.5)
    assert app.strip("ch1")["fader"] == pytest.approx(-8.2)
    page.click("[data-do=lock]")
    # running down the Rack page doesn't move the sliders that go past under the mouse
    page.click('.name[data-rack="ch1"]')
    page.wait_for_selector(".knobs")
    page.set_viewport_size({"width": 1440, "height": 640})
    before = app.strip("ch1")
    page.mouse.move(500, 130)
    time.sleep(0.4)
    for _ in range(12):
        page.mouse.wheel(0, 60)
        time.sleep(0.05)
        if page.evaluate("document.elementFromPoint(500, 400)?.closest('.slide') != null"):
            page.mouse.move(500, 400)
    time.sleep(0.6)
    assert page.evaluate("document.querySelector('main .scroll').scrollTop") > 100
    assert {k: before[k] for k in ("fader", "trim", "fx")} == {k: app.strip("ch1")[k] for k in ("fader", "trim", "fx")}


def test_a_plugins_name_on_the_mix_opens_its_window(app, page):  # noqa: F811
    app.ok("addPlugin", id="ch1", plugin=app.plugin("Test Kit"))
    page.click(".strip [data-window]")
    assert app.wait(lambda: app.strip("ch1")["plugins"][0]["open"])
    page.click(".strip .plugs .add")
    page.wait_for_selector(".card .title")


def test_picking_what_to_record(app, page):  # noqa: F811
    page.click("nav [data-view=Recordings]")
    page.click("[data-taping=inputs]")
    page.wait_for_selector("[data-taping=inputs][aria-pressed=false]")
    page.click("[data-taping=main]")                        # it won't switch off the last one
    time.sleep(0.5)
    assert app.state()["taping"]["main"] and "the main output, 24 bit" in page.inner_text("#main")
    page.click("[data-do=record]")
    page.wait_for_selector("[data-taping=inputs]:disabled")
    time.sleep(1.2)
    page.click("[data-do=record]")
    page.wait_for_selector(".take [data-do=play]:disabled")
    assert "main output only" in page.inner_text(".take")


def test_the_rack_shows_how_far_a_compressor_turns_down(app, page):  # noqa: F811
    kit = app.ok("addPlugin", id="ch6", plugin=app.plugin("Test Kit"))["slot"]
    app.ok("turn", id=kit, index=1, to=0.25)
    page.click('.name[data-rack="ch6"]')
    page.wait_for_function("document.querySelector('[data-less]')?.textContent === 'Turning down 6.0 dB'")
    page.click("nav [data-view=Mix]")
    page.wait_for_function("document.querySelector('[data-squash] b')?.textContent === '6.0' && document.querySelector('[data-squash] i').style.height === '30%'")
    assert page.locator("[data-squash]").count() == 1       # only on channels with a compressor that says


def test_tuning_a_speaker_from_the_screen(app, page):  # noqa: F811
    (app.data / "room-on").write_text("")
    page.click("nav [data-view=Tune]")
    page.wait_for_selector(".graph")
    page.click('[data-speaker="mix8/0"]')
    page.wait_for_selector("h2:text-is('STEW')")
    assert page.locator("[data-do=tuneSound]").is_disabled()        # no mic picked yet
    page.select_option("#tmic", "8")
    assert app.wait(lambda: app.state()["tune"]["mic"] == 8)
    with page.expect_file_chooser() as c:
        page.click("[data-do=tuneFile]")
    c.value.set_files({"name": "my mic.txt", "mimeType": "text/plain", "buffer": b"20 0\n100 0\n1000 0\n10000 0.5\n20000 1\n"})
    page.wait_for_selector("text=my mic.txt")
    page.click("[data-do=tuneSound]")
    page.wait_for_selector("text=Keep quiet")
    page.wait_for_selector(".waiting", timeout=40000)
    page.fill('[data-band="0:db"]', "-4")
    page.keyboard.press("Enter")
    assert app.wait(lambda: app.ok("tuneSee", id="mix8", side=0)["bands"][0]["db"] == -4)
    page.click("[data-do=tuneUse]")
    page.wait_for_selector(".waiting", state="detached")
    assert app.strip("mix8")["tuning"]["bands"][0][0]["db"] == -4
    page.click("[data-do=tuneOn]")
    assert app.wait(lambda: not app.strip("mix8")["tuning"]["on"])
    page.click("#sound")
    page.wait_for_selector("text=Turn the sound off first")
    assert page.locator("[data-do=tuneRing]").is_disabled()


def test_pc_sound_in_setup(app, page):  # noqa: F811
    (app.data / "pc-on").touch()
    page.click("nav [data-view=Setup]")
    page.click("[data-do=addPc]")
    page.wait_for_selector("text=Pretend speakers")
    assert page.locator("[data-do=addPc]").count() == 0         # one is enough
    pc = app.state()["inputs"][-1]["id"]
    assert page.locator(f'[data-edit="{pc}:in"]').input_value() == "100"
    page.wait_for_function("parseFloat(document.querySelector('[data-lev=\"100\"]').style.clipPath.split(' ')[1]) < 50")
    page.click("nav [data-view=Mix]")
    assert page.locator(".strip .name", has_text="PC").count() == 1
    page.click("nav [data-view=Setup]")
    page.select_option(f'[data-edit="{pc}:in"]', "9")
    assert app.wait(lambda: app.strip(pc)["in"] == 9)
    page.wait_for_selector("[data-do=addPc]")
