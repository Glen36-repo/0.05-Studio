"""Opening again by itself after a crash."""
import json
import os
import signal
import subprocess
import time
import pytest
from test_mixer import WIN, App


def stop(pid):
    if WIN:
        subprocess.run(["taskkill", "/F", "/PID", str(pid)], capture_output=True)
    else:
        try:
            os.kill(pid, signal.SIGKILL)
        except OSError:
            pass


@pytest.fixture
def live(tmp_path):
    a = App(tmp_path / "data", extra=("--reopen",))
    yield a
    (a.data / "running.json").unlink(missing_ok=True)       # as if it closed, so nothing opens it again
    if WIN:
        subprocess.run(["taskkill", "/F", "/IM", "0.05 Studio Mix Live.exe"], capture_output=True)
    a.kill()
    if not WIN:
        for p in os.listdir("/proc"):
            try:
                if p.isdigit() and str(a.data) in open(f"/proc/{p}/cmdline").read():
                    stop(int(p))
            except OSError:
                pass


def back(a, secs=25):
    """Waits for the crash, then for the new one."""
    a.ok("crash")
    time.sleep(1)

    def up():
        try:
            return "crashed" in (a.state()["note"] or "")
        except OSError:
            return False
    assert a.wait(up, secs)
    return a.state()


def test_it_opens_again_as_it_was_and_the_sound_fades_in(live):
    live.set(ch6__fader=-3, main__fader=-2)
    live.ok("sound", on=True)
    live.ok("lock", on=True)
    time.sleep(2.5)                                         # long enough to be saved
    s = back(live)
    assert live.strip("ch6")["fader"] == -3 and s["locked"] and "fading back in" in s["note"]
    assert live.wait(lambda: live.state()["sound"], 10)
    assert live.out("main") > -40
    assert not (live.data / "again.json").exists()
    # and again straight away: this time it stays quiet
    s = back(live)
    time.sleep(2)
    assert "off until you turn it on" in s["note"] and not live.state()["sound"] and live.out("main") < -90
    live.ok("lock", on=False)


def test_the_sound_stays_off_if_it_was_off(live):
    live.ok("sound", on=True)
    live.ok("stop")
    time.sleep(0.5)
    s = back(live)
    time.sleep(2)
    assert "still is" in s["note"] and not live.state()["sound"]


def test_it_gives_up_after_a_few(live):
    now = time.time() * 1000
    f = live.data / "running.json"
    was = json.loads(f.read_text())
    was["crashes"] = [now - 3000, now - 2000, now - 1000]
    f.write_text(json.dumps(was))
    live.ok("crash")
    time.sleep(5)
    with pytest.raises(OSError):
        live.state()


def test_a_normal_open_starts_with_the_sound_off(live):
    assert not live.state()["sound"] and live.wait(lambda: json.loads((live.data / "running.json").read_text())["sound"] is False, 3)
    live.ok("sound", on=True)
    assert live.wait(lambda: json.loads((live.data / "running.json").read_text())["sound"], 3)
