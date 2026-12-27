"""Where recordings go, and what goes in them."""
import struct
import time
import wave
from test_mixer import app, scanned  # noqa: F401


def loudest(path):
    with wave.open(str(path)) as w:
        assert w.getsampwidth() == 3
        d = w.readframes(w.getnframes())
        return w.getnchannels(), max(abs(struct.unpack("<i", b"\0" + d[i:i + 3])[0]) for i in range(0, len(d) - 2, 33)) / 2 ** 31


def record(a, secs=2.5):
    a.ok("record", on=True)
    time.sleep(secs)
    a.ok("record", on=False)
    return a.state()["tape"][0]


def test_the_main_output_alone_with_the_sound_off(app):  # noqa: F811
    app.set(ch6__fader=0, main__fader=0)
    app.ok("taping", inputs=False)
    assert not app.do("taping", main=False)["ok"]            # it has to record something
    time.sleep(1)
    t = record(app)
    files = list((app.data / "recordings" / t["id"]).glob("*.wav"))
    assert [f.name for f in files] == ["01 MAIN MIX.wav"] and t["onlyMain"]
    chans, top = loudest(files[0])
    assert chans == 2 and 0.02 < top < 0.502                 # heard, and under Main's limit of -6
    assert "only the main output" in app.do("play", id=t["id"])["error"]
    app.set(main__mute=1)
    time.sleep(0.5)
    t = record(app)
    assert loudest(next((app.data / "recordings" / t["id"]).glob("*.wav")))[1] < 0.001


def test_the_inputs_alone(app):  # noqa: F811
    app.ok("taping", main=False)
    t = record(app, 1.5)
    assert len(list((app.data / "recordings" / t["id"]).glob("*.wav"))) == 7 and not t["onlyMain"]


def test_another_folder_is_used_and_remembered(app):  # noqa: F811
    old = record(app, 1.5)["id"]
    to = app.data.parent / "other drive" / "Band"
    app.ok("taping", folder=str(to), inputs=False)
    assert app.state()["tape"] == [] and app.state()["taping"] == {"folder": str(to), "inputs": False, "main": True}
    t = record(app, 1.5)
    assert (to / t["id"]).is_dir() and (app.data / "recordings" / old).is_dir()
    assert not app.do("taping", folder="Band")["ok"]
    (app.data.parent / "a file").write_text("x")
    assert not app.do("taping", folder=str(app.data.parent / "a file"))["ok"]
    app.ok("record", on=True)
    assert "Stop recording" in app.do("taping", inputs=True)["error"]
    app.ok("record", on=False)
    time.sleep(2.5)
    app.kill()
    # the drive isn't there: it says so, and nothing goes anywhere else
    to.parent.rename(app.data.parent / "unplugged")
    to.parent.write_text("in the way")
    app.start()
    s = app.state()
    assert s["taping"]["folder"] == str(to) and s["tape"] == []
    assert "isn't there" in app.do("record", on=True)["error"]
    to.parent.unlink()
    (app.data.parent / "unplugged").rename(to.parent)
    assert app.wait(lambda: [x["id"] for x in app.state()["tape"]][-1:] == [t["id"]], 5)
