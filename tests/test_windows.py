"""Things only Windows has: ASIO, and the mixer's own window. The build machine registers the pretend driver first."""
import os
import sys
import time
import pytest
from test_mixer import App, app, scanned  # noqa: F401

pytestmark = pytest.mark.skipif(sys.platform != "win32" or not os.environ.get("FAKE_ASIO"), reason="needs Windows and the pretend ASIO driver")


@pytest.fixture
def real(tmp_path):
    a = App(tmp_path / "data", extra=("--real",))
    yield a
    a.kill()


def test_finds_the_studio_192_by_itself_and_plays_through_it(real):
    c = real.state()["card"]
    assert "Studio 192" in c["name"] and c["type"] == "ASIO" and c["buffer"] == 64 and not c["problem"], c
    assert len(c["ins"]) == 26 and len(c["outs"]) == 32
    assert c["inMs"] + c["outMs"] == pytest.approx((64 + 60 + 64 + 80) / 48)
    real.ok("tone", out=9)
    assert real.wait(lambda: abs(real.meters()["ins"][9] + 30.5) < 1, 3)
    assert max(real.meters()["ins"][:9]) < -90          # and nowhere else
    # right round: tone in on 10, through a channel and Stew's monitor, out on 3
    real.ok("edit", id="ch1", **{"in": 9})
    real.set(ch1__send__0=10)
    real.ok("sound", on=True)
    time.sleep(1.2)
    real.ok("tone", out=9)
    assert real.wait(lambda: abs(real.meters()["ins"][2] + 20.5) < 1, 3)


def test_opens_again_on_the_same_card_and_changes_buffer(real):
    real.ok("card", buffer=128)
    time.sleep(2.5)
    real.kill()
    real.start()
    assert real.state()["card"]["buffer"] == 128 and real.wait(lambda: real.meters()["running"], 5)


def test_says_so_when_the_card_is_missing(real):
    real.ok("card", buffer=64)
    r = real.do("card", name="Studio 192 that isn't there")
    assert not r["ok"] and "isn't there" in r["error"] and "isn't there" in real.state()["card"]["problem"]


def test_a_real_crash_in_a_plugin_doesnt_stop_the_program(app):  # noqa: F811
    r = app.ok("addPlugin", id="ch1", plugin=app.plugin("Test Kit"))
    app.ok("turn", id=r["slot"], index=0, to=4 / 5)     # writes to address 0
    assert app.wait(lambda: app.strip("ch1")["plugins"][0]["fault"] == "Crashed")
    before = app.meters()
    time.sleep(1)
    assert app.meters()["running"] and app.p.poll() is None and before["running"]


def test_a_plugins_own_window_shows_over_the_mixer(tmp_path, scanned):  # noqa: F811
    import ctypes
    from ctypes import wintypes
    data = tmp_path / "data"
    data.mkdir()
    (data / "plugins.xml").write_text(scanned[0])
    os.symlink(scanned[1], tmp_path / "plugins", target_is_directory=True)
    a = App(data, window=True)
    try:
        assert a.wait(lambda: a.state()["screens"] >= 1, 40)
        time.sleep(3)
        r = a.ok("addPlugin", id="ch1", plugin=a.plugin("Test Kit"))
        a.ok("openPlugin", id=r["slot"])
        time.sleep(3)
        user, found = ctypes.windll.user32, []

        @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
        def each(h, _):                                 # comes front to back
            text = ctypes.create_unicode_buffer(200)
            user.GetWindowTextW(h, text, 200)
            if user.IsWindowVisible(h) and ("STEW" in text.value or "Studio Mix Live" in text.value):
                box = wintypes.RECT()
                user.GetWindowRect(h, ctypes.byref(box))
                found.append((text.value, box.left, box.top, box.right - box.left, box.bottom - box.top))
            return True

        user.EnumWindows(each, 0)
        os.makedirs("dist", exist_ok=True)
        try:
            from PIL import ImageGrab
            ImageGrab.grab().convert("RGB").save("dist/plugin.jpg", quality=60)
        except Exception as e:                          # only a picture for looking at
            print("no picture:", e)
        assert len(found) == 2 and "Test Kit" in found[0][0], found
        assert found[0][1] >= 0 and found[0][2] >= 0 and found[0][3] > 150 and found[0][4] > 80, found
    finally:
        a.kill()
