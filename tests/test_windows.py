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
        r2 = a.ok("addPlugin", id="ch2", plugin=a.plugin("Test Stereo"))
        a.ok("openPlugin", id=r2["slot"])
        time.sleep(1)
        user = ctypes.windll.user32

        def stack():
            """The program's windows, front to back: what each is, where, and its handle."""
            found = []

            @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
            def each(h, _):
                text = ctypes.create_unicode_buffer(200)
                user.GetWindowTextW(h, text, 200)
                name = next((n for n in ("Test Kit", "Test Stereo", "Studio Mix Live") if n in text.value), None)
                if user.IsWindowVisible(h) and name:
                    box = wintypes.RECT()
                    user.GetWindowRect(h, ctypes.byref(box))
                    found.append((name, box.left, box.top, box.right - box.left, box.bottom - box.top, h))
                return True

            user.EnumWindows(each, 0)
            return found

        def click_the_mixer():                          # a real click, which lands in Edge's process, as Glen's does
            user.SetCursorPos(user.GetSystemMetrics(0) - 60, user.GetSystemMetrics(1) // 2)
            user.mouse_event(2, 0, 0, 0, 0)
            user.mouse_event(4, 0, 0, 0, 0)
            time.sleep(0.5)

        found = stack()
        os.makedirs("dist", exist_ok=True)
        try:
            from PIL import ImageGrab
            ImageGrab.grab().convert("RGB").save("dist/plugin.jpg", quality=60)
        except Exception as e:                          # only a picture for looking at
            print("no picture:", e)
        assert [f[0] for f in found] == ["Test Stereo", "Test Kit", "Studio Mix Live"], found
        assert all(f[1] >= 0 and f[2] >= 0 and f[3] > 150 and f[4] > 80 for f in found[:2]), found
        for slot, name in ((r, "Test Kit"), (r2, "Test Stereo"), (r, "Test Kit")):
            click_the_mixer()
            a.ok("openPlugin", id=slot["slot"])
            time.sleep(0.5)
            assert stack()[0][0] == name, stack()
        # left somewhere it can't be seen, or behind everything
        kit = next(f[5] for f in stack() if f[0] == "Test Kit")
        user.SetWindowPos(kit, -2, -5000, -5000, 0, 0, 1)
        user.SetWindowPos(kit, 1, 0, 0, 0, 0, 3)
        click_the_mixer()
        a.ok("openPlugin", id=r["slot"])
        time.sleep(0.5)
        top = stack()[0]
        assert top[0] == "Test Kit" and top[1] >= 0 and top[2] >= 0, stack()
        # its X closes it, and it opens again
        user.PostMessageW(kit, 0x0010, 0, 0)
        assert a.wait(lambda: not a.strip("ch1")["plugins"][0]["open"], 5)
        a.ok("openPlugin", id=r["slot"])
        assert stack()[0][0] == "Test Kit", stack()
    finally:
        a.kill()
