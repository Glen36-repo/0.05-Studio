"""The PC's own sound on a channel. A file called pc-on in the pretend mixer's folder plays a tone, as Windows would."""
import json, time
from pathlib import Path
from test_mixer import app, scanned  # noqa: F401


def add(app):  # noqa: F811
    i = app.ok("addChannel", name="PC", pc=True)["id"]
    c = app.strip(i)
    assert c["in"] == 100 and c["stereo"] and c["fader"] == -100 and set(c["sends"]) == {-100}
    return i


def test_it_has_its_own_channel(app):  # noqa: F811
    (app.data / "pc-on").touch()
    time.sleep(0.3)
    assert app.state()["pc"] == {"from": "", "problem": ""} and app.meters()["pc"] == -100     # nobody's asked for it
    pc = add(app)
    stew = app.state()["mixes"][0]["id"]
    assert app.wait(lambda: app.state()["pc"]["from"] == "Pretend speakers") and app.wait(lambda: -15 < app.meters()["pc"] < -13)
    app.ok("sound", on=True)
    app.set(main__fader=0)
    assert app.out("main") < -90 and app.out(stew) < -90        # down until it's turned up
    app.set(**{f"{pc}__fader": 0})
    assert -16 < app.out("main") < -12
    app.set(**{f"{pc}__fader": -100, f"{pc}__send__0": 0})
    assert -16 < app.out(stew) < -12 and app.out("main") < -60
    (app.data / "pc-on").unlink()
    assert app.wait(lambda: app.meters()["pc"] < -90, 4)
    # another rate, and it comes back
    (app.data / "pc-on").touch()
    app.ok("card", type="Pretend", name="Pretend Studio 192", rate=44100, buffer=256)
    assert app.wait(lambda: -15 < app.meters()["pc"] < -13)
    app.ok("remove", id=pc)
    assert app.wait(lambda: app.state()["pc"]["from"] == "")
    app.ok("undo")
    assert app.wait(lambda: -15 < app.meters()["pc"] < -13)


def test_picked_as_an_input_and_kept(app):  # noqa: F811
    app.ok("edit", id="ch2", **{"in": 100})
    assert app.strip("ch2")["in"] == 100 and app.strip("ch2")["stereo"]
    app.ok("edit", id="ch2", stereo=False)
    assert app.strip("ch2")["stereo"]                           # always both sides
    app.ok("edit", id="ch3", **{"in": 90})
    assert app.strip("ch3")["in"] == 63
    assert app.wait(lambda: (app.data / "session.json").exists() and json.loads((app.data / "session.json").read_text())["inputs"][1]["in"] == 100)
    app.kill()
    app.start()
    assert app.strip("ch2")["in"] == 100
    app.ok("edit", id="ch2", stereo=False, **{"in": 1})
    assert app.strip("ch2")["in"] == 1 and not app.strip("ch2")["stereo"]


def test_it_isnt_one_of_the_band(app):  # noqa: F811
    (app.data / "pc-on").touch()
    pc = add(app)
    app.ok("bringUp")
    assert app.strip(pc)["fader"] == -100 and app.strip("ch1")["fader"] == -12
    app.set(**{f"{pc}__fader": -12})
    app.ok("startCheck", monitors=True)
    time.sleep(18)
    assert pc not in [c["id"] for c in app.meters()["check"]["cards"]]
    app.ok("stopCheck")
    said = app.ok("learn")["note"]
    s = app.state()
    assert "PC" not in said and pc not in s["learned"]["was"] and s["learned"]["was"]
    assert app.strip(pc)["fader"] == -12 and set(app.strip(pc)["sends"]) == {-100}
    assert app.state()["note"] == ""                            # a steady tone isn't feedback here
    app.ok("record", on=True)
    time.sleep(1)
    app.ok("record", on=False)
    take = json.loads(next(Path(app.data / "recordings").glob("*/take.json")).read_text())
    assert len(take["tracks"]) == 8 and "PC" not in [t["name"] for t in take["tracks"]]

