"""The Plugin Host: a program of its own, with a pretend StudioLive 24R and the made-up band on it."""
import json, os, time
import pytest
from test_mixer import HOST, App, scanned  # noqa: F401


@pytest.fixture
def host(tmp_path, scanned):  # noqa: F811
    data = tmp_path / "data"
    data.mkdir()
    (data / "plugins.xml").write_text(scanned[0])
    os.symlink(scanned[1], tmp_path / "plugins", target_is_directory=True)
    a = App(data, exe=HOST)
    yield a
    a.kill()


def test_starts_silent_with_the_three_singers(host):
    s = host.state()
    assert s["host"] and not s["sound"] and s["card"]["name"] == "Pretend StudioLive 24R"
    assert [(c["name"], c["in"], c["out"], c["fader"], c["ceiling"]) for c in s["inputs"]] == [("STEW", 0, 25, 0, -1), ("CHRIS", 1, 26, 0, -1), ("JAMIE", 2, 27, 0, -1)]
    assert s["fx"] == [] and s["mixes"] == []
    assert host.out("ch1") < -90
    host.ok("sound", on=True)
    assert host.out("ch1") > -30
    host.ok("stop")
    assert host.wait(lambda: host.meters()["strips"]["ch1"][2] < -60, 6)


def test_a_bad_plugin_leaves_the_dry_vocal(host):
    host.ok("sound", on=True)
    p = host.ok("addPlugin", id="ch1", plugin=host.plugin("Test Kit"))["slot"]
    n = next(i for i, s in enumerate(host.strip("ch1")["plugins"]) if s["id"] == p)
    assert n == 0
    before = host.out("ch1")
    host.set(ch1__dry=1)
    assert host.strip("ch1")["dry"] and host.out("ch1") > -30 and before > -40


def test_two_racks_never_share_a_way_back(host):
    r = host.do("edit", id="ch2", out=25)
    assert not r["ok"] and "STEW" in r["error"]
    assert not host.do("edit", id="ch1", stereo=True)["ok"]            # would spill on to 27, which is Chris's
    host.ok("edit", id="ch2", out=-1)
    host.ok("edit", id="ch1", stereo=True)
    assert not host.do("edit", id="ch2", out=26)["ok"]
    host.ok("edit", id="ch2", out=28)
    new = host.ok("addChannel", name="GUEST")["id"]
    assert host.strip(new)["out"] == -1 and host.strip(new)["fader"] == 0


def test_no_mixing_and_no_claude(host):
    for what in ("addMix", "startCheck", "learn", "phones", "soloOut", "buildMix", "bringUp", "learnedSend", "forgetMix", "tuneSound", "tuneMic", "tuneStop"):
        assert not host.do(what, on=True, name="X")["ok"], what
    assert not host.do("taping", main=True)["ok"] and not host.do("speakers", on=True)["ok"]
    for at in ("ch1/send/0", "ch1/pan", "ch1/fx/0", "main/fader"):
        assert not host.call("/api/set", [{"at": at, "to": 0}])["ok"], at
    assert not host.call("/api/claude", {"tool": "get_mix", "with": {}})["ok"]


def test_scenes_and_what_is_saved(host):
    host.ok("addPlugin", id="ch1", plugin=host.plugin("Test Kit"))
    slot = host.strip("ch1")["plugins"][0]["id"]
    host.set(**{f"slot__{slot}__on": 1})
    a = host.ok("saveScene", name="Loud")["id"]
    assert host.state()["scenes"][0]["ticks"]["ch1"]["plugins"]
    host.set(ch1__fader=-12, **{f"slot__{slot}__on": 0})
    moves = host.ok("goScene", id=a)["moves"]
    assert {m["strip"] for m in moves} == {"ch1"}
    s = host.strip("ch1")
    assert s["fader"] == 0 and s["plugins"][0]["on"]
    host.ok("undo")
    assert host.strip("ch1")["fader"] == -12
    file = host.data / "session.json"
    assert host.wait(lambda: file.exists() and json.loads(file.read_text())["inputs"][0]["fader"] == -12)
    host.kill()
    host.start()
    s = host.state()
    assert not s["sound"] and s["fx"] == [] and len(s["inputs"]) == 3
    assert host.strip("ch1")["fader"] == -12 and host.strip("ch1")["plugins"][0]["name"] == "Test Kit" and host.strip("ch3")["out"] == 27


def test_records_the_vocals_and_plays_them_back(host):
    host.ok("record", on=True)
    time.sleep(1.5)
    host.ok("record", on=False)
    t = host.state()["tape"]
    assert len(t) == 1 and not t[0].get("onlyMain")
    host.ok("play", id=t[0]["id"])
    host.ok("stopPlay")


# ---------------------------------------------------------------- the screen
def test_the_screen(host):
    sync = pytest.importorskip("playwright.sync_api")
    with sync.sync_playwright() as p:
        b = p.chromium.launch()
        pg = b.new_page(viewport={"width": 1440, "height": 900})
        errors = []
        pg.on("pageerror", lambda e: errors.append(str(e)))
        pg.goto(host.url)
        pg.wait_for_selector(".strip")
        shots = os.environ.get("SHOTS")
        host.ok("addPlugin", id="ch1", plugin=host.plugin("Test Kit"))
        host.ok("addPlugin", id="ch2", plugin=host.plugin("Test Stereo"))
        assert pg.locator("nav button").all_inner_texts() == ["Racks", "Plugins", "Scenes", "Recordings", "Setup"]
        assert pg.locator("h1").inner_text() == "PLUGIN HOST" and pg.locator(".strip").count() == 3 and pg.locator(".pan").count() == 0
        assert "1 \u2192 26" in pg.locator(".strip").first.inner_text()
        pg.click("#sound")
        pg.wait_for_selector("#sound[aria-pressed=true]")
        time.sleep(1)
        if shots:
            pg.screenshot(path=f"{shots}/racks.png")
        pg.click("text=ALL DRY")
        assert host.wait(lambda: all(s["dry"] for s in host.state()["inputs"]))
        pg.click("text=ALL DRY")
        assert host.wait(lambda: not any(s["dry"] for s in host.state()["inputs"]))
        pg.click(".strip .name >> nth=1")
        pg.wait_for_selector(".chain")
        assert "back on 27" in pg.locator("main").inner_text() and "FX and main" not in pg.locator("main").inner_text()
        if shots:
            pg.screenshot(path=f"{shots}/plugins.png")
        for v in ("Scenes", "Recordings", "Setup"):
            pg.click(f"nav >> text={v}")
            pg.wait_for_timeout(300)
            assert pg.locator("main").inner_text()
            if shots:
                pg.screenshot(path=f"{shots}/{v.lower()}.png")
        text = pg.locator("main").inner_text()
        assert "Digital Send Options" in text and "Studio 192" not in text and "Claude" not in text
        pg.select_option('[data-edit="ch3:out"]', "25")                 # Stew's
        pg.wait_for_selector("footer >> text=STEW already goes back")
        assert host.strip("ch3")["out"] == 27
        b.close()
        assert not errors
