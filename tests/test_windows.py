"""Things only Windows has: ASIO, and the mixer's own window. The build machine registers the pretend driver first."""
import os
import sys
import time
import pytest
from test_mixer import HOST, App, app, scanned  # noqa: F401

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


def test_the_plugin_host_plays_through_a_real_driver(tmp_path):
    a = App(tmp_path / "data", extra=("--real",), exe=HOST)
    try:
        c = a.state()["card"]
        assert c["problem"] == "Pick your sound card"       # it wants the desk, and doesn't grab a Studio 192
        d = next(x for x in c["cards"] if "Studio 192" in x["name"])
        a.ok("card", **d)
        # the tone comes in on 10, goes through Stew's rack and back out on 3
        a.ok("edit", id="ch3", out=-1)
        a.ok("edit", id="ch1", out=2, **{"in": 9})
        a.ok("sound", on=True)
        time.sleep(1.2)
        a.ok("tone", out=9)
        assert a.wait(lambda: abs(a.meters()["ins"][2] + 30.5) < 1, 3)
    finally:
        a.kill()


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
        assert a.wait(lambda: a.state()["inWindow"] >= 1, 40)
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
                    found.append((name, box.left, box.top, box.right - box.left, box.bottom - box.top, h, "top-most" if user.GetWindowLongW(h, -20) & 8 else ""))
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


def test_a_plugins_window_shows_over_the_mixer_in_a_browser(app):  # noqa: F811
    """How Glen had it on 25/12/2026: the mixer in a browser, which Windows sees as a different program."""
    import ctypes
    from ctypes import wintypes
    sync = pytest.importorskip("playwright.sync_api")
    user = ctypes.windll.user32
    user.WindowFromPoint.argtypes, user.WindowFromPoint.restype = [wintypes.POINT], wintypes.HWND
    user.GetAncestor.restype = wintypes.HWND

    def windows():
        found = []

        @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
        def each(h, _):
            text, kind = ctypes.create_unicode_buffer(200), ctypes.create_unicode_buffer(200)
            user.GetWindowTextW(h, text, 200)
            user.GetClassNameW(h, kind, 200)
            if user.IsWindowVisible(h):
                found.append((h, text.value, kind.value))
            return True

        user.EnumWindows(each, 0)
        return found

    def can_be_seen():
        """Whether the plugin's window is what's really on the screen where it sits."""
        h = next((w[0] for w in windows() if "Test Kit" in w[1]), None)
        box = wintypes.RECT()
        if h is None or not user.GetWindowRect(h, ctypes.byref(box)):
            return False
        at = user.WindowFromPoint(wintypes.POINT((box.left + box.right) // 2, (box.top + box.bottom) // 2))
        return user.GetAncestor(at, 2) == h

    for h, _, kind in windows():                        # the build machine's own terminal is in the way
        if "CASCADIA" in kind or "ConsoleWindow" in kind:
            user.ShowWindow(h, 6)
    with sync.sync_playwright() as p:
        b = p.chromium.launch(headless=False, args=["--start-maximized"])
        pg = b.new_context(no_viewport=True).new_page()
        pg.goto(app.url)
        pg.wait_for_selector(".strip")

        def click(sel):                                 # with the real mouse
            x, y = pg.evaluate("""(q) => { const e = document.querySelector(q); e.scrollIntoView({ block: 'center', inline: 'center' }); const r = e.getBoundingClientRect();
                return [window.screenX + (outerWidth - innerWidth) / 2 + r.x + r.width / 2, window.screenY + (outerHeight - innerHeight) + r.y + r.height / 2].map(Math.round) }""", sel)
            user.SetCursorPos(x, y)
            time.sleep(0.1)
            user.mouse_event(2, 0, 0, 0, 0)
            user.mouse_event(4, 0, 0, 0, 0)
            time.sleep(1)

        r = app.ok("addPlugin", id="ch1", plugin=app.plugin("Test Kit"))
        pg.wait_for_selector(".strip [data-window]")
        click("nav [data-view=Rack]")
        pg.wait_for_selector(".card .open")
        click(".card .open")
        assert app.strip("ch1")["plugins"][0]["open"], "the click missed"
        assert can_be_seen(), windows()
        click(".logo")
        assert can_be_seen(), "it went behind the browser"
        h = next(w[0] for w in windows() if "Test Kit" in w[1])
        user.SetWindowPos(h, -2, 0, 0, 0, 0, 0x13)      # behind the lot
        user.SetWindowPos(h, 1, 0, 0, 0, 0, 0x13)
        click(".logo")
        assert not can_be_seen()
        click(".card .open")
        try:
            from PIL import ImageGrab
            os.makedirs("dist", exist_ok=True)
            ImageGrab.grab().convert("RGB").save("dist/plugin.jpg", quality=60)
        except Exception as e:
            print("no picture:", e)
        assert can_be_seen(), windows()
        b.close()
    app.ok("removePlugin", id=r["slot"])


def test_hears_what_windows_is_playing(real, tmp_path):
    """The build machine may have no sound output at all. Then it has to say so, and carry on."""
    import math, struct, warnings, wave, winsound
    pc = real.ok("addChannel", name="PC", pc=True)["id"]
    assert real.wait(lambda: any(real.state()["pc"].values()), 8)
    said = real.state()["pc"]
    warnings.warn(f"PC sound: {said}")                      # so the build log says which it was
    if said["problem"]:
        assert "Windows" in said["problem"] and real.meters()["running"]
    else:
        with wave.open(str(tmp_path / "tone.wav"), "wb") as w:
            w.setnchannels(2); w.setsampwidth(2); w.setframerate(44100)
            w.writeframes(b"".join(struct.pack("<hh", v, v) for v in (int(8000 * math.sin(i * 0.0627)) for i in range(44100))))
        winsound.PlaySound(str(tmp_path / "tone.wav"), winsound.SND_FILENAME | winsound.SND_ASYNC | winsound.SND_LOOP)
        try:
            assert real.wait(lambda: real.meters()["pc"] > -20, 8)
        finally:
            winsound.PlaySound(None, 0)
        assert real.wait(lambda: real.meters()["pc"] < -80, 8)
    real.ok("remove", id=pc)
    assert real.wait(lambda: real.state()["pc"] == {"from": "", "problem": ""}, 8)
