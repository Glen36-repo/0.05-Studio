"""The speakers button, against a made-up Home Assistant, and a sound card that's switched on late or goes off."""
import json
import threading
import time
from http.server import BaseHTTPRequestHandler, HTTPServer
import pytest
from test_claude import Claude
from test_mixer import App


@pytest.fixture
def home():
    class H(BaseHTTPRequestHandler):
        def do_POST(self):
            body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
            s.got.append((self.path, self.headers["Content-Type"], body))
            self.send_response(s.status)
            self.end_headers()

        def log_message(self, *a): pass

    s = HTTPServer(("127.0.0.1", 0), H)
    s.got, s.status = [], 200
    s.hook = f"http://127.0.0.1:{s.server_port}/api/webhook/not-a-real-one"
    threading.Thread(target=s.serve_forever, daemon=True).start()
    yield s
    s.shutdown()
    s.server_close()


@pytest.fixture
def mixer(tmp_path):
    a = App(tmp_path / "data")
    yield a
    a.kill()


ON, OFF = {"speakers": "on"}, {"speakers": "off"}


def test_speakers_come_on_to_silence_and_go_off_after_a_fade(mixer, home):
    a = mixer
    assert "Setup" in a.do("speakers", on=True)["error"] and not a.state()["speakers"]["set"]
    a.ok("speakersAt", address=home.hook)
    assert a.state()["speakers"] == {"set": True, "at": "127.0.0.1", "last": None}
    a.ok("speakers", on=True)
    assert home.got == [("/api/webhook/not-a-real-one", "application/json", ON)] and a.state()["speakers"]["last"] is True
    a.ok("sound", on=True)
    a.ok("speakers", on=True)                               # on, but every fader's down
    a.set(ch1__fader=0, main__fader=0)
    time.sleep(1.5)
    assert "STOP" in a.do("speakers", on=True)["error"] and len(home.got) == 2
    t = time.time()
    a.ok("speakers", on=False)
    assert time.time() - t > 1.1 and not a.state()["sound"] and home.got[-1][2] == OFF and a.state()["speakers"]["last"] is False
    a.ok("speakers", on=True)                               # the band's still playing into it, but the sound is off
    a.ok("lock", on=True)
    assert "locked" in a.do("speakers", on=False)["error"] and home.got[-1][2] == ON


def test_the_address_is_kept_but_never_shown(mixer, home):
    a = mixer
    a.ok("speakersAt", address=f"  {home.hook} ")
    a.kill()
    a.start()
    assert a.state()["speakers"]["set"] and "not-a-real-one" not in json.dumps(a.state())
    a.do("addMix", name="X")
    time.sleep(2.5)
    assert "not-a-real-one" not in (a.data / "session.json").read_text()
    for bad in ("https://x.ui.nabu.casa/api/webhook/a", "http://example.com/api/webhook/a", "http://8.8.8.8/api/webhook/a", "http://ha.local:8123/", "http://ha.local:8123/api/webhook/", "http://a@ha.local/api/webhook/a", "http://172.32.0.1/api/webhook/a", "ha.local"):
        assert not a.do("speakersAt", address=bad)["ok"], bad
    assert a.state()["speakers"]["at"] == "127.0.0.1"       # a bad one doesn't lose the good one
    for good in ("http://homeassistant.local:8123/api/webhook/a", "http://192.168.1.5:8123/api/webhook/a"):
        a.ok("speakersAt", address=good)
    a.ok("speakersAt", address="")
    assert not a.state()["speakers"]["set"] and not (a.data / "speakers.json").exists()


def test_home_assistant_not_there_or_unhappy(mixer, home):
    a = mixer
    a.ok("speakersAt", address=home.hook)
    home.status = 500
    assert "500" in a.do("speakers", on=True)["error"]
    a.ok("speakersAt", address="http://127.0.0.1:9/api/webhook/a")
    a.ok("sound", on=True)
    e = a.do("speakers", on=False)["error"]
    assert "didn't answer" in e and "may still be on" in e and a.state()["speakers"]["last"] is None and not a.state()["sound"]


def test_claude_can_switch_them(mixer, home):
    a = mixer
    a.ok("speakersAt", address=home.hook)
    c = Claude(a.port)
    try:
        c.ok("switch_speakers", to="on")
        assert home.got[-1][2] == ON and "speakers on" in a.state()["claude"]["said"]
        c.no("switch_speakers", to="maybe")
        assert "not-a-real-one" not in json.dumps(c.ok("get_setup"))
        a.ok("claude", on=False)
        assert "look only" in c.no("switch_speakers", to="off")
        a.ok("claude", on=True)
        a.ok("lock", on=True)
        assert "locked" in c.no("switch_speakers", to="off") and len(home.got) == 1
        a.ok("lock", on=False)
        assert "pretend" in c.no("do_action", action="startUp", **{"with": {"on": True}})
    finally:
        c.close()


def test_a_card_switched_on_late_is_picked_up(tmp_path):
    off = tmp_path / "data" / "card-off"
    off.parent.mkdir()
    off.touch()
    a = App(off.parent)
    try:
        assert "switched off" in a.state()["card"]["problem"] and not a.meters()["running"]
        time.sleep(6)                                       # a look or two finds nothing, and does no harm
        assert not a.meters()["running"]
        off.unlink()
        assert a.wait(lambda: a.meters()["running"], 20)
        s = a.state()
        assert not s["card"]["problem"] and not s["sound"] and not s["note"]
    finally:
        a.kill()


def test_a_card_that_goes_quiet_and_comes_back(mixer):
    a = mixer
    a.ok("sound", on=True)
    off = a.data / "card-off"
    off.touch()
    assert a.wait(lambda: not a.state()["sound"] and not a.meters()["running"], 12)
    off.unlink()
    assert a.wait(lambda: a.meters()["running"], 25)
    s = a.state()
    assert not s["sound"] and "come back" in s["note"]
    a.ok("sound", on=True)
