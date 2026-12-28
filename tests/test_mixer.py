"""The whole program with a pretend Studio 192, a made-up band, and plugins that misbehave on purpose."""
import json, os, subprocess, sys, time, urllib.error, urllib.request
from pathlib import Path
import pytest

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / os.environ.get("BUILD", "build")
EXE, HOST = (next(p for p in BUILD.glob(f"{t}_artefacts/**/{n}*") if p.is_file() and p.name in (n, n + ".exe")) for t, n in (("StudioMix", "0.05 Studio Mix Live"), ("PluginHost", "0.05 Plugin Host")))
WIN = sys.platform == "win32"


class App:
    def __init__(self, data, port=int(os.environ.get("STUDIO_TEST_PORT", 8791)), extra=(), window=False, exe=EXE):
        self.window = window
        self.data, self.url, self.extra, self.exe = Path(data), f"http://127.0.0.1:{port}", extra, exe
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
        cmd = [str(self.exe), *card, *([] if self.window else ["--no-window"]), "--data", str(self.data), "--port", str(self.port), "--plugins", str(plugins), *[e for e in self.extra if e != "--real"]]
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
    def do(self, what, /, **k):
        r = self.call("/api/do", {"do": what, **k})
        return r
    def ok(self, what, /, **k):
        r = self.do(what, **k)
        assert r["ok"], r
        return r
    def strip(self, i):
        s = self.state()
        return next(x for x in [*s["inputs"], *s["fx"], *s["mixes"], s["main"]] if x["id"] == i)
    def out(self, i, secs=1.2):
        """Loudest the strip's output gets over a bit more than one bar of the band."""
        time.sleep(1.2)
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
            try:
                if f():
                    return True
            except (FileNotFoundError, PermissionError):    # a file it's still saving: Windows won't open one as it's swapped
                pass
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


def test_a_shell_that_moves_its_list_opens_the_right_plugins(app):
    """WaveShell does this, and Waves 9.92 starts itself again when asked about MIDI (a crash in our pretend one). Before JUCE was patched, neither of these opened."""
    for name in ("Shell Stereo", "Shell Kit"):
        app.ok("addPlugin", id="ch1", plugin=app.plugin(name))
    app.set(ch1__fader=0, main__fader=0)
    app.ok("sound", on=True)
    time.sleep(0.5)
    stereo, kit = app.strip("ch1")["plugins"]
    assert not stereo["fault"] and not kit["fault"]
    app.ok("turn", id=kit["id"], index=0, to=1 / 5)         # Late: only shows if it really is its own plugin's setting
    assert app.wait(lambda: app.strip("ch1")["plugins"][1]["ms"] == pytest.approx(10))
    time.sleep(2.5)
    app.kill()
    app.start()
    assert [(p["name"], p["fault"], p["missing"]) for p in app.strip("ch1")["plugins"]] == [("Shell Stereo", "", False), ("Shell Kit", "", False)]
    assert app.wait(lambda: app.strip("ch1")["plugins"][1]["ms"] == pytest.approx(10))


def test_a_plugin_that_crashes_as_it_opens_never_reaches_the_mix(app):
    app.ok("sound", on=True)
    r = app.do("addPlugin", id="ch1", plugin=app.plugin("Shell Bad"))
    assert not r["ok"] and "crashed in a test while opening" in r["error"], r
    r = app.call("/api/claude", {"tool": "add_plugin", "with": {"channel": app.strip("ch1")["name"], "plugin": "shell bad"}})
    assert not r["ok"] and "crashed in a test" in r["error"], r
    assert app.state()["sound"] and app.meters()["running"] and not app.strip("ch1")["plugins"]
    assert not (app.data / "opening.txt").exists()
    assert (app.data / "plugin-tries.txt").read_text().count("crashed in a test") == 2
    app.ok("addPlugin", id="ch1", plugin=app.plugin("Shell Kit"))


def test_a_file_that_isnt_a_plugin_only_fails_itself(app):
    (app.data.parent / "plugins" / "Rubbish.vst3").write_text("not a plugin")
    try:
        app.ok("scan")
        assert app.wait(lambda: not app.state()["plugins"]["on"], 60)
        found = app.call("/api/plugins")
        assert [b["name"] for b in found["bad"]] == ["Rubbish"] and len(found["list"]) == 5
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


UP = dict(ch1__fader=-6, ch2__fader=-2, ch3__fader=-3, ch4__fader=-12, ch5__fader=-9, ch6__fader=-12, ch7__fader=-12, main__fader=-6)


def test_auto_sets_the_faders_builds_the_monitors_and_locks(app):
    app.set(**UP)
    assert app.do("learn")["error"].startswith("Only")
    app.ok("startCheck", steps=False, monitors=True)
    assert app.wait(lambda: app.meters()["check"]["state"] != "running", 90), app.meters()["check"]
    c = app.meters()["check"]
    assert c["state"] == "locked", c
    s = {x["id"]: x for x in app.state()["inputs"]}
    assert all(abs(s[k.split("__")[0]]["fader"] - v) <= 6.05 for k, v in UP.items() if k != "main__fader")
    assert app.wait(lambda: len(app.meters()["off"]) == 7, 10)
    off = app.meters()["off"]
    done = [x["id"] for x in c["cards"] if x["state"] == "set" and "limit" not in x["note"]]
    assert len(done) >= 4 and all(abs(off[i]) < 2.5 for i in done), (off, c["cards"])
    # his own voice well over the others in his own speaker, and it's the other way round in Chris's
    sends = {i: x["sends"] for i, x in s.items()}
    assert sends["ch1"][0] > sends["ch1"][1] + 5 and sends["ch2"][1] > sends["ch2"][0] + 5
    app.ok("closeCheck")
    app.ok("undo")
    assert app.strip("ch1")["fader"] == -6 and app.strip("ch1")["sends"][0] == -100


def test_learn_analyse_fix_and_keep(app):
    app.set(**UP)
    assert app.wait(lambda: app.do("analyse")["ok"], 40)
    app.ok("learn")
    app.ok("analyse")
    assert app.state()["finds"]["list"] == [f for f in app.state()["finds"]["list"] if not f["moves"]]
    app.set(ch3__fader=-9)
    app.ok("analyse")
    f = next(f for f in app.state()["finds"]["list"] if f["id"] == "level:ch3")
    app.ok("fix", id="level:ch3")
    assert app.strip("ch3")["fader"] == pytest.approx(-3, abs=0.7) and f["moves"][0]["by"] == pytest.approx(6, abs=0.7)
    app.set(ch3__fader=-6)
    app.ok("analyse")
    was = app.strip("ch3")["target"]
    app.ok("keep", id="level:ch3")
    assert app.strip("ch3")["target"] == pytest.approx(was - 3, abs=0.7)


def test_learn_keeps_the_monitors_and_a_soundcheck_goes_back_to_them(app):
    stew, chris = (m["id"] for m in app.state()["mixes"][:2])
    sends = lambda i: app.strip(i)["sends"]  # noqa: E731
    learned = lambda: app.state()["learned"]  # noqa: E731
    assert learned() == {"was": {}, "mon": {}} and "Nothing" in app.do("learnedSend", id=stew, strip="ch1", to=-3)["error"]
    app.set(**UP, ch1__send__0=-8, ch6__send__0=-14)
    r = {}
    assert app.wait(lambda: r.update(app.do("learn")) or r["ok"], 40)
    assert "Monitors: " + app.state()["mixes"][0]["name"] + "." in r["note"]
    mon = learned()["mon"]
    assert list(mon) == [stew] and mon[stew]["sends"]["ch1"]["send"] == mon[stew]["sends"]["ch1"]["was"] == -8 and mon[stew]["sends"]["ch3"]["send"] == -100
    # touching it up moves nothing now, and goes back
    app.ok("learnedSend", id=stew, strip="ch6", to=-20)
    app.ok("learnedSend", id=stew, strip="ch6", back=True)
    assert learned()["mon"][stew]["sends"]["ch6"]["send"] == -14
    app.ok("learnedSend", id=stew, strip="ch6", to=-11)
    was = app.strip("ch3")["target"]
    app.ok("target", id="ch3", to=was + 2)
    app.ok("target", id="ch3", back=True)
    assert app.strip("ch3")["target"] == pytest.approx(was) == learned()["was"]["ch3"] and sends("ch6")[0] == -14
    for bad in ({"id": "ch1", "strip": "ch6", "to": 0}, {"id": stew, "strip": "nope", "to": 0}, {"id": stew}, {"id": chris, "strip": "ch1", "to": 0}):
        assert not app.do("learnedSend", **bad)["ok"], bad
    # it's kept with the scene, and in the file
    app.ok("saveScene", name="Pub")
    kept = learned()
    app.ok("forgetMix", id=stew)
    assert learned()["mon"] == {}
    app.ok("undo")
    assert learned() == kept
    app.ok("forgetMix", id=stew)
    app.ok("goScene", id=app.state()["sceneNow"])
    assert learned()["mon"] == {}                                   # touching up is saved in the scene that's in use, like the targets
    while learned() != kept:
        app.ok("undo")
    # quieter on the day: he still hears himself as loud as he liked it
    app.set(ch1__trim=-4)
    app.ok("startCheck", steps=False, monitors=True)
    assert app.wait(lambda: app.meters()["check"]["state"] != "running", 90) and app.meters()["check"]["state"] == "locked", app.meters()["check"]
    assert app.wait(lambda: abs(sends("ch1")[0] + 4) < 1.2 and abs(sends("ch6")[0] + 11) < 1.2, 8), (sends("ch1"), sends("ch6"))
    assert sends("ch3")[0] == -100 and sends("ch2")[1] > -60       # off stays off, and Chris's came from the recipe
    app.ok("undo")
    assert app.wait(lambda: abs(sends("ch1")[0] + 8) < 0.1 and sends("ch2")[1] == -100, 5)


def test_the_monitors_follow_while_the_band_plays_and_let_go_of_a_hand(app):
    stew = app.state()["mixes"][0]["id"]
    send = lambda i: app.strip(i)["sends"][0]  # noqa: E731
    app.set(**UP, ch1__send__0=-8, ch6__send__0=-14, ch7__send__0=-10)
    assert app.wait(lambda: app.do("learn")["ok"], 40)
    app.ok("learnedSend", id=stew, strip="ch1", to=-2)
    app.ok("learnedSend", id=stew, strip="ch6", to=-8)
    app.ok("startCheck", steps=False, monitors=True)
    assert app.wait(lambda: send("ch6") > -13.5, 30) and app.meters()["check"]["state"] == "running"
    a, t = send("ch6"), time.time()
    time.sleep(4)
    assert 0.5 < send("ch6") - a < 0.3 * (time.time() - t + 1) + 0.1        # creeping, not jumping
    app.set(ch6__send__0=-20)
    time.sleep(3)
    assert send("ch6") == -20 and app.meters()["check"]["state"] == "running"
    app.ok("stop")
    was = send("ch1")
    time.sleep(2)
    assert send("ch1") == was


def test_moving_a_fader_by_hand_or_stop_ends_its_part_in_auto(app):
    app.set(**UP)
    app.ok("startCheck", steps=True, monitors=False)
    assert app.meters()["check"]["prompt"]["big"] == "DRUMS"
    app.ok("check", button="skip")
    assert app.meters()["check"]["prompt"]["big"] == "BASS"
    assert not app.do("check", button="goto", step=6)["ok"]
    app.ok("stop")
    assert app.meters()["check"]["state"] == "stopped"


def test_split_lines_up_a_late_side_and_undo_works(app):
    app.set(ch6__fader=0, main__fader=0)
    app.ok("sound", on=True)
    dry = app.out("ch6")
    r = app.ok("addPlugin", id="ch6", plugin=app.plugin("Test Kit"))
    app.ok("split", id="ch6", on=True, freq=False)
    assert app.out("ch6") == pytest.approx(dry, abs=1)
    app.ok("movePlugin", id=r["slot"], by=1)
    assert app.strip("ch6")["plugins"][0]["lane"] == 1
    assert app.out("ch6") == pytest.approx(dry + 6, abs=1)          # the plain side and this one together
    app.ok("turn", id=r["slot"], index=0, to=1 / 5)                 # 10 ms late: a 55 Hz note would half cancel if it wasn't lined up
    assert app.wait(lambda: abs(app.strip("ch6")["ms"] - 10) < 0.01)
    assert app.out("ch6") == pytest.approx(dry + 6, abs=1)
    b = app.ok("addPlugin", id="ch6", plugin=app.plugin("Test Stereo"), lane=2)
    app.ok("addPlugin", id="ch6", plugin=app.plugin("Test Stereo"), lane=3)
    assert [p["lane"] for p in app.strip("ch6")["plugins"]] == [1, 2, 3]
    app.ok("split", id="ch6", on=True, freq=True)
    app.set(ch6__hz=1000, ch6__lane__0=-3)
    assert app.out("ch6") == pytest.approx(dry - 3, abs=1.2)
    time.sleep(2.5)
    app.kill()
    app.start()
    s = app.strip("ch6")
    assert s["split"] == {"on": True, "freq": True, "hz": 1000, "levels": [-3, 0]} and [p["lane"] for p in s["plugins"]] == [1, 2, 3] and s["plugins"][1]["id"] == b["slot"]
    app.ok("split", id="ch6", on=False)
    assert [p["lane"] for p in app.strip("ch6")["plugins"]] == [0, 0, 0]
    app.ok("undo")
    assert [p["lane"] for p in app.strip("ch6")["plugins"]] == [1, 2, 3]


def test_big_knob_moves_a_plugin_setting_and_copies_with_the_chain(app):
    r = app.ok("addPlugin", id="ch6", plugin=app.plugin("Test Kit"))
    app.ok("lastMoved", id="ch6", clear=True)
    assert "slot" not in app.ok("lastMoved", id="ch6")
    app.ok("turn", id=r["slot"], index=1, to=0.4)
    time.sleep(0.3)
    m = app.ok("lastMoved", id="ch6")
    assert m["param"] == "Level" and m["value"] == pytest.approx(0.4)
    app.ok("setKnob", id="ch6", n=0, name="BOOM", targets=[{"slot": m["slot"], "index": 1, "param": "Level", "lo": 0, "hi": 1}, {"fx": 0, "param": "REVERB", "lo": -40, "hi": 0}])
    app.set(ch6__knob__0=1)
    assert app.wait(lambda: app.strip("ch6")["fx"][0] == 0)
    loud = app.out("ch6")
    app.set(ch6__knob__0=0.25)
    assert app.out("ch6") == pytest.approx(loud - 12, abs=1) and app.strip("ch6")["fx"][0] == -30
    app.ok("copyChain", id="ch6", to="ch4")
    c = app.strip("ch4")
    assert c["knobs"][0]["name"] == "BOOM" and c["knobs"][0]["targets"][0]["slot"] == c["plugins"][0]["id"] != r["slot"]
    app.ok("undo")
    assert app.strip("ch4")["knobs"][0]["name"] == "" and app.strip("ch4")["plugins"] == []


def test_a_and_b_keep_two_lots_of_settings(app):
    r = app.ok("addPlugin", id="ch6", plugin=app.plugin("Test Kit"))
    a = app.out("ch6")
    app.ok("ab", id="ch6")
    app.ok("turn", id=r["slot"], index=1, to=1.0)
    time.sleep(0.3)
    assert app.strip("ch6")["ab"] == "B" and app.out("ch6") == pytest.approx(a + 6, abs=1)
    app.ok("ab", id="ch6")
    assert app.out("ch6") == pytest.approx(a, abs=1)
    app.ok("ab", id="ch6")
    assert app.out("ch6") == pytest.approx(a + 6, abs=1)


def test_a_phone_only_reaches_its_own_mix(app):
    s = app.state()
    stew, chris = s["mixes"][0], s["mixes"][1]
    assert s["phones"] == 0 and stew["key"] != chris["key"]
    app.ok("phones", on=True)
    port = app.state()["phones"]

    def ask(path, key, body=None, **h):
        q = urllib.request.Request(f"http://127.0.0.1:{port}{path}", None if body is None else json.dumps(body).encode(), {"X-Key": key, "X-Studio": "1", **h})
        with urllib.request.urlopen(q, timeout=10) as r:
            return r.read()

    def refused(*a, **h):
        with pytest.raises(urllib.error.HTTPError) as e:
            ask(*a, **h)
        return e.value.code in (403, 404)

    me = json.loads(ask("/api/me", stew["key"]))
    assert me["who"] == "STEW" and [x["id"] for x in me["sends"] if x["mine"]] == ["ch1"] and "key" not in me
    assert json.loads(ask("/api/me", stew["key"], {"sends": [{"id": "ch6", "to": -5}, {"id": "main", "to": 6}, {"id": "ch1", "to": 99}], "level": -3, "main": 10}))["ok"]
    c = app.strip("ch6")["sends"]
    assert c[0] == -5 and c[1] == -100 and app.strip("ch1")["sends"][0] == 6 and app.strip("ch6")["fader"] == -100 and app.strip("main")["fader"] == -100
    assert app.strip(stew["id"])["fader"] == -3
    for bad in ("/api/state", "/api/meters", "/api/plugins", "/app.js"):
        assert refused(bad, stew["key"])
    assert refused("/api/me", "") and refused("/api/me", "wrongwrongwrong") and refused("/api/me", stew["key"], {"level": 0}, **{"X-Studio": "0"})
    assert refused("/api/do", stew["key"], {"do": "sound", "on": True}) and not app.state()["sound"]
    app.ok("newKey", id=stew["id"])
    assert refused("/api/me", stew["key"]) and json.loads(ask("/api/me", chris["key"]))["who"] == "CHRIS"
    app.ok("phones", on=False)
    with pytest.raises(OSError):
        ask("/api/me", chris["key"])


def test_record_and_play_back_into_other_inputs(app):
    app.set(ch6__fader=0, main__fader=0)
    live = app.out("ch6")
    app.ok("record", on=True, name="Tuesday")
    time.sleep(4)
    assert not app.do("play", id="x")["ok"] and not app.do("card", buffer=128)["ok"]
    app.ok("record", on=False)
    t = app.state()["tape"][0]
    assert t["name"] == "Tuesday" and 3 < t["secs"] < 6 and t["mb"] > 3 and not t["lost"]
    files = sorted(p.name for p in (app.data / "recordings" / t["id"]).glob("*.wav"))
    assert files[0] == "01 STEW.wav" and "07 DRUMS.wav" in files and files[-1] == "08 MAIN MIX.wav"
    app.ok("edit", id="ch6", **{"in": 20})              # nothing's plugged in there, so only the recording can be heard
    assert app.wait(lambda: app.meters()["strips"]["ch6"][2] < -90)
    app.ok("play", id=t["id"])
    assert app.out("ch6") == pytest.approx(live, abs=1)
    assert app.wait(lambda: not app.meters()["tape"]["playing"], 10)
    app.ok("play", id=t["id"])
    app.ok("seek", to=2)
    assert app.meters()["tape"]["at"] >= 2
    app.ok("stopPlay")
    assert app.wait(lambda: app.meters()["strips"]["ch6"][2] < -60, 6)
    for bad in ("..", "../data", "nope", ""):
        assert not app.do("deleteTake", id=bad)["ok"]


def test_recording_survives_a_power_cut(app):
    app.ok("record", on=True)
    time.sleep(8)
    app.kill()
    app.start()
    t = app.state()["tape"][0]
    assert t["secs"] >= 3
    app.ok("play", id=t["id"])
    assert app.out("ch6") > -40


def test_a_scene_keeps_each_persons_monitor_after_a_mix_is_removed(app):
    mixes = [m["id"] for m in app.state()["mixes"]]
    app.set(**{f"ch1__send__{i}": -i - 1 for i in range(5)})
    sid = app.ok("saveScene", name="Mons")["id"]
    app.ok("editScene", id=sid, ticks=[{"strip": "ch1", "col": "monitors", "on": True}])
    app.ok("remove", id=mixes[1])                           # CHRIS goes
    app.set(**{f"ch1__send__{i}": -30 for i in range(4)})
    app.ok("goScene", id=sid)
    assert app.strip("ch1")["sends"][:5] == [-1, -3, -4, -5, -100]      # JAMIE, GLEN and CAL still get their own


def test_undo_of_a_remove_keeps_what_was_added_since(app):
    app.ok("remove", id="ch2")
    new = app.ok("addChannel", name="KEYS")["id"]
    app.ok("move", id=new, by=-1)
    app.ok("undo")
    assert [c["name"] for c in app.state()["inputs"]] == ["STEW", "CHRIS", "JAMIE", "JAMIE GTR", "CHRIS GTR", "BASS", "KEYS", "DRUMS"]
    first = app.state()["mixes"][0]["id"]
    app.set(ch1__send__0=-7, ch1__send__1=-8)
    app.ok("remove", id=first)
    app.ok("addMix", name="KEYS")
    app.ok("undo")
    assert [m["name"] for m in app.state()["mixes"]] == ["STEW", "CHRIS", "JAMIE", "GLEN", "CAL", "KEYS"] and app.strip("ch1")["sends"][:3] == [-7, -8, -100]


def test_lock_holds_for_every_screen(app):
    app.set(ch1__fader=-10)
    app.ok("lock", on=True)
    assert "locked" in app.call("/api/set", [{"at": "ch1/fader", "to": 0}])["error"] and app.strip("ch1")["fader"] == -10
    for what, k in (("remove", {"id": "ch1"}), ("undo", {}), ("addChannel", {"name": "X"}), ("card", {})):
        assert "locked" in app.do(what, **k)["error"]
    app.ok("sound", on=True)
    app.ok("stop")
    assert not app.state()["sound"]
    app.ok("lock", on=False)
    app.set(ch1__fader=0)
    assert app.strip("ch1")["fader"] == 0


def test_a_saved_mix_with_odd_bits_still_opens(app):
    app.set(ch1__fader=-5)
    time.sleep(2.5)
    app.kill()
    f = app.data / "session.json"
    s = json.loads(f.read_text())
    s["inputs"][1]["part"] = "\u00e9"
    s["inputs"][0]["knobs"] = [{"name": "X"}]
    s["chains"] = [{"name": "bad"}, 7]
    s["scenes"] = [3, {"id": "s90", "name": "Old", "ticks": {"ch1": {"monitors": True}}, "values": {"ch1": {"sends": [-9, -8]}}}]
    f.write_text(json.dumps(s))
    app.start()
    st = app.state()
    assert app.strip("ch1")["fader"] == -5 and st["inputs"][1]["part"] == "o" and st["chains"] == [] and [x["name"] for x in st["scenes"]] == ["Old"]
    app.ok("goScene", id="s90")
    assert app.strip("ch1")["sends"][:2] == [-9, -8]
