"""Speaker tuning, with a pretend room: a boomy 125 Hz at the tuning mic, and each singer's mic keenest on its own monitor at 2500 Hz."""
import json
import time
import pytest
from test_mixer import app, scanned  # noqa: F401


@pytest.fixture
def room(app):  # noqa: F811
    (app.data / "room-on").write_text("")
    time.sleep(0.4)                     # the card looks now and then
    app.ok("tuneMic", **{"in": 8})
    return app


def see(a, i="mix8", side=0): return a.ok("tuneSee", id=i, side=side)
def near(c, hz): import math; return c[round(24 * math.log2(hz / 20))]


def tune(a, kind="sound", i="mix8", side=0, **k):
    a.ok("tune", id=i, side=side, kind=kind, **k)
    stages, loudest = set(), -100
    end = time.time() + 40
    while time.time() < end:
        m = a.meters()
        if not m["tune"]:
            a.said = a.state()["tune"]["said"]
            assert loudest <= -17.9
            return stages
        stages.add(m["tune"]["stage"])
        loudest = max(loudest, m["tune"]["db"])
        time.sleep(0.05)
    raise AssertionError("it never finished")


def test_measures_a_speaker_suggests_an_eq_and_checks_it(room):
    a = room
    assert {"quiet", "level", "sweep"} <= tune(a)
    s = see(a)
    assert s["spots"] == 1 and s["draft"] and near(s["level"], 125) - near(s["level"], 1000) > 6
    assert abs(near(s["after"], 125) - near(s["after"], 1000)) < 3
    assert any(b["db"] < -4 and 90 < b["hz"] < 170 for b in s["bands"]) and all(-9 <= b["db"] <= 3 for b in s["bands"])
    assert "tuning" not in a.strip("mix8")                  # nothing's changed until Glen says so
    a.ok("tuneBand", id="mix8", side=0, n=0, db=-5)          # touched up first
    a.ok("tuneUse", id="mix8", side=0, use=True)
    t = a.strip("mix8")["tuning"]
    assert t["on"] and t["bands"][0][0]["db"] == -5 and t["bands"][1] == [] and not see(a)["draft"]
    tune(a, "check")
    s = see(a)
    assert abs(near(s["checked"], 125) - near(s["after"], 125)) < 1.5
    # a second spot adds to the first, and starting again doesn't
    tune(a)
    assert see(a)["spots"] == 2
    tune(a, fresh=True)
    assert see(a)["spots"] == 1
    # it's all there after opening again
    a.ok("tuneUse", id="mix8", side=0, use=False)
    time.sleep(2.5)
    was = see(a)
    a.kill()
    a.start()
    now = see(a)
    assert a.strip("mix8")["tuning"] == t and now["spots"] == 1 and now["bands"] == was["bands"] and near(now["level"], 125) == pytest.approx(near(was["level"], 125), abs=0.2)
    assert a.state()["tune"]["mic"] == 8 and not a.state()["sound"]


def test_finds_what_would_ring_first(room):
    a = room
    a.set(ch1__send__0=0)
    tune(a, "ring")
    s = see(a)
    assert s["ring"]["before"] - s["ring"]["after"] > 2
    assert s["ring"]["mics"] == ["STEW"] and not s["ring"]["guess"] and "CHRIS, JAMIE" in a.said     # the others can't hear his monitor
    assert any(b["ring"] and 2300 < b["hz"] < 2700 and b["db"] <= -3 for b in s["bands"])
    before = s["ring"]["after"]
    assert -14 < s["ring"]["before"] < 6
    a.set(ch1__send__0=-6)                                   # it follows the faders, with nothing played again
    assert see(a)["ring"]["after"] == pytest.approx(before - 6, abs=0.3)
    a.set(ch1__send__0=-100)
    assert see(a)["ring"]["guess"]
    # notches stay when the tone is done after, and the other way round
    a.ok("tuneUse", id="mix8", side=0, use=True)
    tune(a)
    kinds = [b["ring"] for b in see(a)["bands"]]
    assert True in kinds and False in kinds


def test_it_only_plays_when_nothing_can_feed_back(room):
    a = room
    a.ok("sound", on=True)
    assert "sound off" in a.do("tune", id="mix8", side=0, kind="sound")["error"]
    a.ok("stop")
    a.ok("tune", id="main", side=1, kind="sound")
    assert "tuning a speaker" in a.do("sound", on=True)["error"] and "tuning a speaker" in a.do("tone", out=0)["error"] and "tuning a speaker" in a.do("startCheck")["error"]
    assert not a.do("tune", id="mix8", side=0, kind="sound")["ok"]
    time.sleep(0.5)
    a.ok("stop")
    assert a.meters()["tune"] is None and "STOP" in a.state()["tune"]["said"] and see(a, "main", 1).get("spots", 0) == 0
    a.ok("tune", id="mix8", side=0, kind="sound")
    (a.data / "card-off").write_text("")                    # the card goes quiet part way
    assert a.wait(lambda: a.meters()["tune"] is None, 15) and "sound card" in a.state()["tune"]["said"]
    (a.data / "card-off").unlink()


def test_a_mic_that_hears_nothing_and_a_speaker_with_no_output(room):
    a = room
    a.ok("tuneMic", **{"in": 12})
    tune(a)
    assert "didn't hear" in a.said and not see(a).get("spots")
    a.ok("tuneMic", **{"in": -1})
    assert "Pick the input" in a.do("tune", id="mix8", side=0, kind="sound")["error"]
    a.ok("edit", id="mix8", out=-1)
    assert "output" in a.do("tune", id="mix8", side=0, kind="ring")["error"]
    assert not a.do("tune", id="ch1", side=0, kind="sound")["ok"] and not a.do("tune", id="mix9", side=1, kind="sound")["ok"] and not a.do("tuneSee", id="gone", side=0)["ok"]


def test_bands_by_hand(app):  # noqa: F811
    a = app
    a.ok("tuneAdd", id="main", side=1, hz=400, db=-40, q=99)
    b = a.strip("main")["tuning"]["bands"]
    assert b[0] == [] and (b[1][0]["hz"], b[1][0]["db"], b[1][0]["q"]) == (400, -15, 20)
    a.ok("tuneBand", id="main", side=1, n=0, db=30)
    assert a.strip("main")["tuning"]["bands"][1][0]["db"] == 6
    time.sleep(1.6)
    a.ok("tuneOn", id="main", on=False)
    assert not a.strip("main")["tuning"]["on"]
    a.ok("undo")
    assert a.strip("main")["tuning"]["on"]
    a.ok("tuneDrop", id="main", side=1, n=0)
    a.ok("undo")
    assert len(a.strip("main")["tuning"]["bands"][1]) == 1
    a.ok("tuneClear", id="main", side=1)
    assert a.strip("main")["tuning"]["bands"][1] == []
    for _ in range(12):
        a.ok("tuneAdd", id="main", side=0)
    assert "most" in a.do("tuneAdd", id="main", side=0)["error"] and not a.do("tuneBand", id="main", side=0, n=12, db=0)["ok"]
    assert not a.do("tuneBand", id="main", side=0, n=0, hz="x" * 5)["ok"] or a.strip("main")["tuning"]["bands"][0][0]["hz"] >= 20


def test_the_mics_own_file(room):
    a = room
    assert "mic's file" in a.do("tuneFile", name="x.txt", text="hello")["error"]
    tune(a)
    plain = see(a)["level"]
    a.ok("tuneFile", name="mic.txt", text="\n".join(f"{f}\t{4 if f > 3000 else 0}" for f in (20, 100, 3000, 3001, 10000, 20000)))
    assert a.state()["tune"]["file"] == "mic.txt"
    tune(a, fresh=True)
    now = see(a)["level"]
    assert (near(plain, 8000) - near(plain, 500)) - (near(now, 8000) - near(now, 500)) == pytest.approx(4, abs=0.6)
    a.ok("tuneFile", name="", text="")
    assert a.state()["tune"]["file"] == ""


def test_damaged_settings_dont_matter(room):
    a = room
    a.ok("tuneAdd", id="mix8", side=0, hz=200, db=-3)
    time.sleep(2.5)
    a.kill()
    f = a.data / "session.json"
    s = json.loads(f.read_text())
    s["mixes"][0]["tuning"] = {"on": True, "bands": [[{"hz": "nan", "db": 900, "q": -4, "on": True}] * 40, 7]}
    s["tuned"] = {"speakers": {"mix8/0": {"spots": [[1, 2], "x"], "loops": 4, "draft": 1}, "x": 3}, "mic": {"in": 900, "curve": [1]}}
    f.write_text(json.dumps(s))
    a.start()
    b = a.strip("mix8")["tuning"]["bands"][0]
    assert len(b) == 12 and all(x["db"] <= 6 and x["q"] >= 0.3 for x in b)
    see(a)
