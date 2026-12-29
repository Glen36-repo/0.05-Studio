"""The Plugin Host: a program of its own, with a pretend StudioLive 24R and the made-up band on it."""
import json, os, time, urllib.error, urllib.request
import pytest
from test_mixer import HOST, App, scanned  # noqa: F401


TABLET = int(os.environ.get("TABLET_TEST_PORT", 8839))


@pytest.fixture
def host(tmp_path, scanned):  # noqa: F811
    data = tmp_path / "data"
    data.mkdir()
    (data / "plugins.xml").write_text(scanned[0])
    os.symlink(scanned[1], tmp_path / "plugins", target_is_directory=True)
    a = App(data, exe=HOST, extra=("--tablet-port", str(TABLET)))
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


def test_times_the_usb_delay(host):
    """Hiss down a rack's way back, listened for on the same channel coming in. The pretend desk only sends it back with loop-on."""
    assert host.state()["usb"] == {"running": False, "said": ""}
    host.ok("delay")
    assert host.wait(lambda: not host.state()["usb"]["running"] and host.state()["usb"]["said"], 8)
    u = host.state()["usb"]
    assert "Nothing came back on channel 26" in u["said"] and "ms" not in u
    (host.data / "loop-on").write_text("")
    time.sleep(1.0)
    host.ok("delay")
    assert host.wait(lambda: host.state()["usb"].get("ms") is not None, 8)
    u = host.state()["usb"]
    assert (u["ch"], u["said"], u["buffer"]) == (25, "", host.state()["card"]["buffer"])
    assert u["samples"] == u["buffer"] + 172 and u["ms"] == round(u["samples"] / u["rate"] * 1000, 2)   # the card's own block, and 172 more
    assert -1 < u["backDb"] < 1
    assert host.out("ch1") < -90                                       # it never came on
    host.ok("sound", on=True)
    r = host.do("delay")
    assert not r["ok"] and "sound off" in r["error"]
    assert not host.do("delay", id="nobody")["ok"]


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


# ---------------------------------------------------------------- the tablet
def ask(path, body=None, key="", **headers):
    q = urllib.request.Request(f"http://127.0.0.1:{TABLET}/tablet/{path}", None if body is None else json.dumps(body).encode(),
                               {"X-Studio": "1", **({"Authorization": f"Bearer {key}"} if key else {}), **headers})
    try:
        with urllib.request.urlopen(q, timeout=20) as r:
            return r.status, json.load(r)
    except urllib.error.HTTPError as e:
        return e.code, e.read()


def add(host):
    host.ok("tablet", what="on")
    host.ok("tablet", what="pin")
    return ask("pair", {"pin": host.state()["tablet"]["pin"], "name": "Lenovo"})[1]["key"]


def test_the_tablet_needs_to_be_let_in(host):
    with pytest.raises(OSError):                                       # nothing listens until it's turned on
        ask("hello")
    assert not host.do("tablet", what="pin")["ok"]
    host.ok("tablet", what="on")
    assert ask("hello")[1]["app"] == "plugin-host" and not ask("hello")[1]["known"]
    for path in ("state", "meters", "nope"):
        assert ask(path)[0] == 401, path
    assert ask("pair", {"pin": "", "name": "x"})[0] == 401 and ask("do/dry", {"on": True})[0] == 401
    key = add(host)
    assert ask("state", key=key)[0] == 200 and not host.state()["tablet"]["pin"]
    assert key not in (host.data / "tablet.json").read_text()
    assert ask("state", key=key, Origin="http://evil.example")[0] == 403 and ask("state", key=key, Host="evil.example")[0] == 403
    assert ask("do/dry", {"on": True}, key=key, **{"X-Studio": "0"})[0] == 403
    host.kill()
    host.start()                                                       # still on, and still knows it
    assert ask("hello", key=key)[1]["known"]
    host.ok("tablet", what="forget", id=host.state()["tablet"]["tablets"][0]["id"])
    assert ask("state", key=key)[0] == 401
    host.ok("tablet", what="off")
    with pytest.raises(OSError):
        ask("hello")


def test_a_guessed_pin_runs_out(host):
    host.ok("tablet", what="on")
    host.ok("tablet", what="pin")
    pin = host.state()["tablet"]["pin"]
    for _ in range(5):
        assert ask("pair", {"pin": "x", "name": "x"})[0] == 401
    assert ask("pair", {"pin": pin, "name": "x"})[0] == 401


def test_the_tablet_works_the_racks(host):
    key = add(host)
    host.ok("addPlugin", id="ch1", plugin=host.plugin("Test Kit"))
    slot = host.strip("ch1")["plugins"][0]["id"]

    def do(what, /, **b):
        return ask("do/" + what, b, key)

    assert do("undo")[0] == 409 and host.strip("ch1")["plugins"]                # not a plugin going in
    r = ask("state", key=key)[1]
    assert not r["undo"]
    assert [x["name"] for x in r["racks"]] == ["STEW", "CHRIS", "JAMIE"] and r["racks"][0]["plugins"][0]["id"] == slot and not r["sound"]
    assert do("set", at="ch1/fader", to=-6)[0] == 200 and host.strip("ch1")["fader"] == -6
    assert do("set", at=f"slot/{slot}/on", to=0)[0] == 200 and not host.strip("ch1")["plugins"][0]["on"]
    assert do("dry", on=True)[0] == 200 and all(s["dry"] for s in host.state()["inputs"])
    assert do("dry", on=False)[0] == 200 and not any(s["dry"] for s in host.state()["inputs"])
    every = ask("settings", {"id": slot}, key)[1]["settings"]
    assert every and all(x["name"] and 0 <= x["value"] <= 1 for x in every)
    n, was = next((x["index"], x["value"]) for x in every if x["name"] == "Level")
    assert do("turn", id=slot, index=n, to=0.75)[0] == 200
    now = ask("settings", {"id": slot, "want": [n]}, key)[1]["settings"]
    assert len(now) == 1 and now[0]["value"] != was
    assert do("undo")[0] == 200 and ask("settings", {"id": slot, "want": [n]}, key)[1]["settings"][0]["value"] == was
    assert do("set", at="ch1/fader", to=-3)[0] == 200 and ask("state", key=key)[1]["undo"] == "STEW level"
    assert do("undo")[0] == 200 and host.strip("ch1")["fader"] == -6
    assert do("ab", id="ch1")[0] == 200 and host.strip("ch1")["ab"] == "B"
    assert "ch1" in ask("meters", key=key)[1]["strips"]
    # and nothing else
    for at in ("ch1/ceiling", "ch1/trim", "main/fader", "ch1/lane/0", "group/0", "nope"):
        assert do("set", at=at, to=0)[0] == 409, at
    for what in ("sound", "stop", "addPlugin", "removePlugin", "edit", "card", "goScene", "tablet", "updateNow", "lock", "record"):
        assert do(what, on=True, id=slot, what="pin")[0] == 409, what
    assert do("turn", id=slot, index=9999, to=0.5)[0] == 409 and do("turn", id="nope", index=0, to=0.5)[0] == 409
    host.ok("lock", on=True)
    assert do("set", at="ch1/fader", to=0)[0] == 409 and host.strip("ch1")["fader"] == -6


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
        pg.click("[aria-label=Tablet]")
        pg.click("text=Add a tablet")
        pg.wait_for_selector("text=/PIN \\d{3} \\d{3}/")
        if shots:
            pg.screenshot(path=f"{shots}/tablet.png")
        text = pg.locator("main").inner_text()
        assert "Digital Send Options" in text and "Studio 192" not in text and "Claude" not in text
        pg.select_option('[data-edit="ch3:out"]', "25")                 # Stew's
        pg.wait_for_selector("footer >> text=STEW already goes back")
        assert host.strip("ch3")["out"] == 27
        b.close()
        assert not errors
