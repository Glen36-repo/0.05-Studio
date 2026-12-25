"""The whole program with a pretend Studio 192, a made-up band, and plugins that misbehave on purpose."""
import json, os, subprocess, sys, time, urllib.error, urllib.request
from pathlib import Path
import pytest

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / os.environ.get("BUILD", "build")
EXE = next(p for p in BUILD.glob("StudioMix_artefacts/**/0.05 Studio Mix Live*") if p.is_file() and p.name.endswith(("Live", ".exe")))
WIN = sys.platform == "win32"


class App:
    def __init__(self, data, port=8791, extra=()):
        self.data, self.url, self.extra = Path(data), f"http://127.0.0.1:{port}", extra
        self.port = port
        self.start()

    def start(self):
        plugins = self.data.parent / "plugins"
        if not plugins.exists():
            plugins.mkdir()
            for p in BUILD.glob("Test*_artefacts/**/*.vst3"):
                if p.parent.name == "VST3":
                    if WIN:
                        import shutil
                        shutil.copytree(p, plugins / p.name)
                    else:
                        os.symlink(p, plugins / p.name)
        card = [] if "--real" in self.extra else ["--pretend"]
        cmd = [str(EXE), *card, "--no-window", "--data", str(self.data), "--port", str(self.port), "--plugins", str(plugins), *[e for e in self.extra if e != "--real"]]
        self.p = subprocess.Popen(cmd if WIN else ["xvfb-run", "-a", *cmd], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=not WIN)
        for _ in range(150):
            try:
                self.state()
                return
            except OSError:
                time.sleep(0.2)
        raise RuntimeError("didn't start")

    def kill(self):
        if WIN:
            subprocess.run(["taskkill", "/F", "/T", "/PID", str(self.p.pid)], capture_output=True)
        else:
            import signal
            os.killpg(self.p.pid, signal.SIGKILL)
        self.p.wait()

    def call(self, path, body=None, **headers):
        q = urllib.request.Request(self.url + path, None if body is None else json.dumps(body).encode(), {"X-Studio": "1", **headers})
        with urllib.request.urlopen(q, timeout=60) as r:
            return json.load(r)

    def state(self): return self.call("/api/state")
    def meters(self): return self.call("/api/meters")
    def set(self, **k): return self.call("/api/set", [{"at": a.replace("__", "/"), "to": v} for a, v in k.items()])
    def do(self, what, **k):
        r = self.call("/api/do", {"do": what, **k})
        return r
    def ok(self, what, **k):
        r = self.do(what, **k)
        assert r["ok"], r
        return r
    def strip(self, i):
        s = self.state()
        return next(x for x in [*s["inputs"], *s["fx"], *s["mixes"], s["main"]] if x["id"] == i)
    def out(self, i, secs=1.2):
        """Loudest the strip's output gets over a bit more than one bar of the band."""
        time.sleep(0.5)
        best, end = -100, time.time() + secs
        while time.time() < end:
            best = max(best, *self.meters()["strips"][i][2:4])
            time.sleep(0.03)
        return best
    def plugin(self, name):
        return next(p["id"] for p in self.call("/api/plugins")["list"] if p["name"] == name)
    def wait(self, f, secs=10):
        end = time.time() + secs
        while time.time() < end:
            if f():
                return True
            time.sleep(0.05)
        return False


@pytest.fixture(scope="session")
def scanned(tmp_path_factory):
    """Finds the plugins once, so each test can start from that."""
    a = App(tmp_path_factory.mktemp("scan") / "data")
    a.ok("scan")
    assert a.wait(lambda: not a.state()["plugins"]["on"], 90)
    text = (a.data / "plugins.xml").read_text()
    folder = a.data.parent / "plugins"
    a.kill()
    return text, folder


@pytest.fixture
def app(tmp_path, scanned):
    data = tmp_path / "data"
    data.mkdir()
    (data / "plugins.xml").write_text(scanned[0])
    os.symlink(scanned[1], tmp_path / "plugins", target_is_directory=True)
    a = App(data)
    yield a
    a.kill()


def test_starts_silent_with_every_fader_down(app):
    s = app.state()
    assert not s["sound"] and all(c["fader"] == -100 for c in s["inputs"]) and s["main"]["fader"] == -100
    assert [c["name"] for c in s["inputs"]] == ["STEW", "CHRIS", "JAMIE", "JAMIE GTR", "CHRIS GTR", "BASS", "DRUMS"]
    app.set(ch1__fader=0, main__fader=0)
    assert app.out("main") < -90
    app.ok("sound", on=True)
    assert app.out("main") > -35
    app.ok("stop")
    assert app.wait(lambda: app.meters()["strips"]["main"][2] < -60, 6)


def test_monitor_mix_is_separate(app):
    app.ok("sound", on=True)
    stew = app.state()["mixes"][0]["id"]
    app.set(ch6__send__0=0)
    assert app.out(stew) > -30 and app.out("main") < -90
    app.ok("copyMix", id=stew, to=app.state()["mixes"][3]["id"])
    assert app.strip("ch6")["sends"][3] == 0
    app.ok("undo")
    assert app.strip("ch6")["sends"][3] == -100


def test_refuses_nonsense(app):
    before = app.state()
    for body in ([{"at": "ch1/gain", "to": 3}], [{"at": "nope/fader", "to": 3}], [{"at": "ch1/fader", "to": "loud"}], [{"at": "ch1/fader", "to": 0}, {"at": "zz", "to": 0}], {}, [{"at": "ch1/send/99", "to": 0}]):
        assert not app.call("/api/set", body)["ok"]
    for what in ("explode", "addPlugin", "remove", "goScene", "edit"):
        assert not app.do(what)["ok"]
    assert app.state()["inputs"] == before["inputs"]
    app.set(ch1__fader=99, ch1__pan=-7)
    assert app.strip("ch1")["fader"] == 10 and app.strip("ch1")["pan"] == -1


def test_other_web_pages_are_kept_out(app):
    for h in ({"Host": "evil.example"}, {"Origin": "http://evil.example"}, {"X-Studio": "0"}):
        with pytest.raises(urllib.error.HTTPError) as e:
            app.call("/api/set", [{"at": "ch1/fader", "to": 0}], **h)
        assert e.value.code == 403


def test_plugin_changes_the_sound_and_its_settings_come_back(app):
    app.set(ch6__fader=0, main__fader=0)
    app.ok("sound", on=True)
    dry = app.out("ch6")
    r = app.ok("addPlugin", id="ch6", plugin=app.plugin("Test Kit"))
    assert r["askMs"] is None
    app.ok("turn", id=r["slot"], index=1, to=1.0)      # its level, all the way up: twice as loud
    assert app.out("ch6") == pytest.approx(dry + 6, abs=1)
    time.sleep(2.5)
    app.kill()                                          # pulled out of the wall
    app.start()
    assert not app.state()["sound"]
    p = app.strip("ch6")["plugins"][0]
    assert p["name"] == "Test Kit" and not p["fault"] and app.strip("ch6")["fader"] == 0
    assert app.out("ch6") == pytest.approx(dry + 6, abs=1)
    app.ok("removePlugin", id=p["id"])
    assert app.out("ch6") == pytest.approx(dry, abs=1)
    app.ok("undo")
    assert app.out("ch6") == pytest.approx(dry + 6, abs=1)


@pytest.mark.parametrize("mode,says", [(3, "Made bad sound"), (4, "Crashed"), (5, "Got far too loud")])
def test_a_bad_plugin_only_takes_itself_out(app, mode, says):
    app.set(ch1__fader=0, ch6__fader=0, main__fader=0)
    app.ok("sound", on=True)
    dry = app.out("ch6")
    r = app.ok("addPlugin", id="ch6", plugin=app.plugin("Test Kit"))
    app.ok("openPlugin", id=r["slot"])                  # with its window open, the likely way to find out
    app.ok("turn", id=r["slot"], index=0, to=mode / 5)
    assert app.wait(lambda: app.strip("ch6")["plugins"][0]["fault"] == says)
    assert app.out("ch6") == pytest.approx(dry, abs=1) and app.out("main") > -35 and app.out("main") <= -5.9
    app.ok("retryPlugin", id=r["slot"])
    assert app.state()["sound"]


def test_delay_is_shown_asked_about_and_measured(app):
    r = app.ok("addPlugin", id="ch1", plugin=app.plugin("Test Kit"))
    app.ok("turn", id=r["slot"], index=0, to=1 / 5)     # late, and says so: 480 samples
    assert app.wait(lambda: abs(app.strip("ch1")["ms"] - 10) < 0.01)
    app.set(**{f"slot__{r['slot']}__on": 0})
    assert app.strip("ch1")["ms"] == 0
    app.set(**{f"slot__{r['slot']}__on": 1})
    app.ok("turn", id=r["slot"], index=0, to=2 / 5)     # late, and doesn't say: 192 samples
    assert app.wait(lambda: app.strip("ch1")["ms"] == 0)
    time.sleep(0.3)
    app.ok("measure", id="ch1")
    assert app.strip("ch1")["plugins"][0]["measuredMs"] == pytest.approx(4.0) and app.strip("ch1")["ms"] == pytest.approx(4.0)
    # a saved chain that adds delay, loaded from the list, keeps its place and its time
    app.ok("turn", id=r["slot"], index=0, to=1 / 5)
    assert app.wait(lambda: abs(app.strip("ch1")["ms"] - 10) < 0.01)
    app.ok("saveChain", id="ch1", name="Late one")
    app.ok("loadChain", id="ch2", name="Late one")
    assert app.strip("ch2")["ms"] == pytest.approx(10)


def test_stereo_only_plugin_on_a_mono_channel(app):
    app.ok("sound", on=True)
    dry = app.out("ch6")
    app.ok("addPlugin", id="ch6", plugin=app.plugin("Test Stereo"))
    assert app.out("ch6") == pytest.approx(dry, abs=1)
    app.ok("edit", id="ch6", stereo=True)
    c = app.strip("ch6")
    assert c["stereo"] and not c["plugins"][0]["fault"] and app.out("ch6") > dry - 1


def test_scene_moves_only_what_is_ticked(app):
    r = app.ok("addPlugin", id="ch1", plugin=app.plugin("Test Kit"))
    app.set(ch1__fader=-3, ch4__fader=-6, ch4__pan=-1, ch4__send__0=-10, main__fader=-4)
    sid = app.ok("saveScene", name="Full band")["id"]
    app.set(ch1__fader=-20, ch4__fader=-30, ch4__pan=0.5, ch4__send__0=0, main__fader=-10, ch4__mute=1)
    app.ok("turn", id=r["slot"], index=1, to=1.0)
    app.ok("editScene", id=sid, ticks=[{"strip": "ch1", "col": "fader", "on": False}, {"strip": "ch1", "col": "plugins", "on": True}])
    time.sleep(0.2)
    moves = app.ok("previewScene", id=sid)["moves"]
    assert {(m["strip"], m["what"]) for m in moves} == {("ch4", "fader"), ("ch4", "pan"), ("ch4", "mute"), ("ch1", "Test Kit")}
    assert app.strip("ch4")["fader"] == -30             # looking doesn't move anything
    app.ok("goScene", id=sid)
    c = app.strip("ch4")
    assert (c["fader"], c["pan"], c["mute"], c["sends"][0]) == (-6, -1, False, 0) and app.strip("ch1")["fader"] == -20 and app.strip("main")["fader"] == -10
    assert app.ok("previewScene", id=sid)["moves"] == []
    app.ok("undo")
    c = app.strip("ch4")
    assert (c["fader"], c["pan"], c["mute"]) == (-30, 0.5, True) and len(app.ok("previewScene", id=sid)["moves"]) == 4


def test_removing_a_mix_shifts_the_rest_and_undo_puts_it_back(app):
    app.set(**{f"ch1__send__{i}": -i - 1 for i in range(5)})
    first = app.state()["mixes"][0]["id"]
    app.ok("remove", id=first)
    assert [m["name"] for m in app.state()["mixes"]] == ["CHRIS", "JAMIE", "GLEN", "CAL"] and app.strip("ch1")["sends"][:5] == [-2, -3, -4, -5, -100]
    app.ok("undo")
    assert app.state()["mixes"][0]["name"] == "STEW" and app.strip("ch1")["sends"][:5] == [-1, -2, -3, -4, -5]


def test_damaged_file_is_kept_and_a_missing_plugin_keeps_its_settings(app):
    r = app.ok("addPlugin", id="ch1", plugin=app.plugin("Test Kit"))
    app.ok("turn", id=r["slot"], index=1, to=0.25)
    time.sleep(2.5)
    app.kill()
    f = app.data / "session.json"
    good = f.read_text()
    f.write_text(good.replace("Test Kit.vst3", "Gone.vst3"))
    app.start()
    p = app.strip("ch1")["plugins"][0]
    assert p["missing"] and p["fault"]
    app.set(ch1__fader=-3)
    time.sleep(2.5)
    app.kill()
    assert json.loads(f.read_text())["inputs"][0]["plugins"][0]["settings"] == json.loads(good)["inputs"][0]["plugins"][0]["settings"]
    f.write_text(good[:200])
    app.start()
    assert "damaged" in app.state()["note"] and (app.data / "session.broken.json").exists() and len(app.state()["inputs"]) == 7


def test_a_plugin_that_crashed_while_opening_is_left_off(app):
    app.ok("addPlugin", id="ch1", plugin=app.plugin("Test Kit"))
    time.sleep(2.5)
    app.kill()
    (app.data / "opening.txt").write_text("Test Kit")
    app.start()
    p = app.strip("ch1")["plugins"][0]
    assert p["missing"] and "Test Kit" in app.state()["note"]
    app.ok("retryPlugin", id=p["id"])
    assert not app.strip("ch1")["plugins"][0]["fault"]


def test_a_file_that_isnt_a_plugin_only_fails_itself(app):
    (app.data.parent / "plugins" / "Rubbish.vst3").write_text("not a plugin")
    try:
        app.ok("scan")
        assert app.wait(lambda: not app.state()["plugins"]["on"], 60)
        found = app.call("/api/plugins")
        assert [b["name"] for b in found["bad"]] == ["Rubbish"] and len(found["list"]) == 2
    finally:
        (app.data.parent / "plugins" / "Rubbish.vst3").unlink()


def test_changing_the_buffer_turns_the_sound_off_and_keeps_working(app):
    app.set(ch6__fader=0, main__fader=0)
    app.ok("addPlugin", id="ch6", plugin=app.plugin("Test Kit"))
    app.ok("sound", on=True)
    app.ok("card", buffer=256)
    s = app.state()
    assert not s["sound"] and s["card"]["buffer"] == 256
    app.ok("sound", on=True)
    assert app.out("main") > -35


def test_plugin_window_opens_and_closing_the_plugin_closes_it(app):
    r = app.ok("addPlugin", id="ch1", plugin=app.plugin("Test Kit"))
    app.ok("openPlugin", id=r["slot"])
    assert app.strip("ch1")["plugins"][0]["open"]
    app.ok("removePlugin", id=r["slot"])
    app.ok("undo")
    assert not app.strip("ch1")["plugins"][0]["open"]


def test_a_removed_plugin_can_be_forgotten(app):
    """After a hundred more moves its undo is dropped. That once froze the program, as it closed on the wrong thread."""
    app.ok("addPlugin", id="ch1", plugin=app.plugin("Test Kit"))
    app.ok("removePlugin", id=app.strip("ch1")["plugins"][0]["id"])
    for i in range(110):
        app.call("/api/set", [{"at": f"ch{i % 7 + 1}/fader", "to": -i / 10}])
    time.sleep(0.5)
    app.ok("tap")
    assert app.meters()["running"]
