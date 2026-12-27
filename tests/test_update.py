"""Updates, against a made-up GitHub. The whole thing, installer and all, is installer/try_update.py on the build machine."""
import hashlib
import json
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import pytest
from test_claude import Claude
from test_mixer import WIN, App

KEY = "github_pat_pretend_0123456789"
SETUP = b"not really an installer" * 9000


def release(v, **k):
    return {"tag_name": "v" + v, "draft": False, "prerelease": False, "assets": [{"name": f"0.05-Studio-Mix-Live-Setup-{v}.exe", "url": "HERE/asset", "digest": "sha256:" + hashlib.sha256(SETUP).hexdigest()}], **k}


@pytest.fixture
def github(monkeypatch, tmp_path):
    class H(BaseHTTPRequestHandler):
        def do_GET(self):
            auth = self.headers.get("Authorization")
            s.asked.append((self.path, auth))
            where = f"http://127.0.0.1:{s.server_port}"
            if self.path == "/file":
                return self.answer(200, SETUP)
            if auth != f"Bearer {KEY}":
                return self.answer(401, b"")
            if s.status != 200:
                return self.answer(s.status, b"")
            if self.path == "/asset":
                assert self.headers["Accept"] == "application/octet-stream"
                time.sleep(s.slow)
                self.send_response(302)
                self.send_header("Location", where + "/file")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            self.answer(200, json.dumps(s.releases).replace("HERE", where).encode())

        def answer(self, code, body):
            self.send_response(code)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *a): pass

    s = ThreadingHTTPServer(("127.0.0.1", 0), H)
    s.asked, s.status, s.slow, s.releases = [], 200, 0, [release("99.0.0")]
    threading.Thread(target=s.serve_forever, daemon=True).start()
    monkeypatch.setenv("STUDIO_UPDATE_URL", f"http://127.0.0.1:{s.server_port}/releases")
    monkeypatch.setenv("LOCALAPPDATA", str(tmp_path / "local"))
    yield s
    s.shutdown()
    s.server_close()


@pytest.fixture
def mixer(github, tmp_path):
    a = App(tmp_path / "data")
    yield a
    a.kill()


def test_the_key_is_kept_once_github_takes_it(mixer, github):
    a = mixer
    u = a.state()["update"]
    assert u["on"] and not u["hasKey"] and "key" in a.do("updateCheck")["error"]
    assert "doesn't look like" in a.do("updateKey", key="hello")["error"] and github.asked == []
    assert "doesn't accept" in a.do("updateKey", key=KEY[:-1] + "8")["error"] and not a.state()["update"]["hasKey"]
    github.status = 404
    assert "can't see Studio" in a.do("updateKey", key=KEY)["error"] and not a.state()["update"]["hasKey"]
    github.status = 200
    a.ok("updateKey", key=f" {KEY}\n")
    u = a.state()["update"]
    assert u["hasKey"] and u["found"] == "99.0.0" and KEY not in json.dumps(a.state())
    if WIN:
        assert KEY.encode() not in (a.data.parent / "local" / "0.05" / "github.key").read_bytes()
    assert not any(KEY.encode() in f.read_bytes() for f in a.data.rglob("*") if f.is_file())


def test_only_a_newer_finished_release_counts(mixer, github):
    a = mixer
    now = a.state()["version"]
    for some in ([], [release(now)], [release("0.0.9")], [release("99.0.0", draft=True), release("98.0.0", prerelease=True), release(now)], [{"tag_name": "v99.0.0", "draft": False, "prerelease": False, "assets": []}]):
        github.releases = some
        a.ok("updateKey", key=KEY)
        assert a.state()["update"]["found"] is None
    github.releases = [release("0.100.0")]                  # numbers, not letters
    a.ok("updateCheck")
    assert a.state()["update"]["found"] == "0.100.0"
    github.status = 401
    assert "run out" in a.do("updateCheck")["error"]


def test_it_downloads_checks_and_never_gives_the_key_away(mixer, github):
    a = mixer
    a.ok("updateKey", key=KEY)
    a.ok("sound", on=True)
    assert "sound off" in a.do("updateNow")["error"]
    a.ok("stop")
    a.ok("record", on=True)
    assert "recording" in a.do("updateNow")["error"]
    a.ok("record", on=False)
    a.ok("updateNow")
    assert a.wait(lambda: a.state()["update"]["text"].startswith("Not updated"), 20)
    text = a.state()["update"]["text"]                      # it's only made up, so this is as far as it gets
    assert ("couldn't start the installer" if WIN else "only install on Windows") in text, text
    assert [k for p, k in github.asked if p == "/file"] == [None]
    assert (a.data / "updates" / "0.05-Studio-Mix-Live-Setup-99.0.0.exe").read_bytes() == SETUP
    a.ok("sound", on=True)                                  # and it carries on


def test_a_damaged_download_and_sound_turned_on_meanwhile_stop_it(mixer, github):
    a = mixer
    github.releases[0]["assets"][0]["digest"] = "sha256:" + "0" * 64
    a.ok("updateKey", key=KEY)
    a.ok("updateNow")
    assert a.wait(lambda: "damaged" in a.state()["update"]["text"], 20)
    assert not list((a.data / "updates").glob("*.exe"))
    github.releases, github.slow = [release("99.0.0")], 1.5
    a.ok("updateCheck")
    a.ok("updateNow")
    assert "already" in a.do("updateNow")["error"]
    a.ok("sound", on=True)
    assert a.wait(lambda: "sound off" in a.state()["update"]["text"], 20)
    assert a.state()["sound"]


def test_claude_and_a_locked_screen_cant_update(mixer, github):
    a = mixer
    a.ok("updateKey", key=KEY)
    c = Claude(a.port)
    try:
        for what in ("updateNow", "updateKey", "updateCheck"):
            c.no("do_action", action=what)
    finally:
        c.close()
    a.ok("lock", on=True)
    assert "locked" in a.do("updateNow")["error"]


def test_a_pretend_mixer_doesnt_look(tmp_path):
    a = App(tmp_path / "data")
    try:
        assert not a.state()["update"]["on"] and "pretend" in a.do("updateCheck")["error"]
    finally:
        a.kill()
