"""The installed mixer updates itself to a newer build from a pretend GitHub that wants the key.

For the build machine only: `python installer/try_update.py <setup.exe> <newer setup.exe>`. Installs, updates, uninstalls.
"""
import hashlib
import json
import os
import shutil
import subprocess
import sys
import threading
import time
import urllib.request
import winreg
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

URL = "http://127.0.0.1:8775"
KEY = "github_pat_pretend_0123456789"
APP = Path(os.environ["ProgramFiles"]) / "0.05 Studio Mix Live" / "0.05 Studio Mix Live.exe"
WHERE = r"Software\Microsoft\Windows\CurrentVersion\Uninstall\{6E0B5C14-92D7-4B0E-A8A3-005A192C0505}_is1"
DATA = Path(os.environ["LOCALAPPDATA"]) / "0.05 STUDIO MIX"


def call(path, body=None):
    req = urllib.request.Request(URL + path, None if body is None else json.dumps(body).encode(), {"X-Studio": "1"})
    with urllib.request.urlopen(req, timeout=20) as r:
        return json.load(r)


def do(what, **k):
    return call("/api/do", {"do": what, **k})


def wait(what, ok, seconds=120):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        try:
            if got := ok():
                return got
        except (OSError, ValueError):
            pass
        time.sleep(0.5)
    raise SystemExit(f"waited {seconds:.0f} s for: {what}")


def installed():
    with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, WHERE, 0, winreg.KEY_READ | winreg.KEY_WOW64_64KEY) as k:
        return winreg.QueryValueEx(k, "DisplayVersion")[0]


def main():
    setup, newer = (Path(a).resolve() for a in sys.argv[1:3])
    leaked = []

    class GitHub(BaseHTTPRequestHandler):
        def do_GET(self):
            auth = self.headers.get("Authorization")
            if self.path == "/file":                        # the other server GitHub sends downloads to
                if auth:
                    leaked.append(self.path)
                self.send_response(200)
                self.send_header("Content-Length", str(newer.stat().st_size))
                self.end_headers()
                with open(newer, "rb") as f:
                    shutil.copyfileobj(f, self.wfile)
                return
            if auth != f"Bearer {KEY}":
                return self.send_error(401)
            here = f"http://127.0.0.1:{srv.server_port}"
            if self.path == "/asset":
                self.send_response(302)
                self.send_header("Location", here + "/file")
                self.end_headers()
                return
            body = json.dumps([{"tag_name": "v99.0.0", "draft": False, "prerelease": False, "assets": [
                {"name": newer.name, "url": here + "/asset", "digest": "sha256:" + hashlib.sha256(newer.read_bytes()).hexdigest()}]}]).encode()
            self.send_response(200)
            self.end_headers()
            self.wfile.write(body)

    srv = ThreadingHTTPServer(("127.0.0.1", 0), GitHub)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    subprocess.run([str(setup), "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART"], check=True)
    first = installed()
    subprocess.Popen([str(APP)], env={**os.environ, "STUDIO_UPDATE_URL": f"http://127.0.0.1:{srv.server_port}/releases"})
    wait("the mixer to open", lambda: call("/api/state")["update"]["on"])
    time.sleep(3)
    old = json.loads((DATA / "running.json").read_text())
    print("open:", old)
    assert not do("updateKey", key=KEY[:-1] + "8")["ok"], "it kept a key GitHub refused"
    r = do("updateKey", key=KEY)
    assert r["ok"], r
    assert call("/api/state")["update"]["found"] == "99.0.0"
    r = do("updateNow")
    assert r["ok"], r
    seen = []

    def updated():
        if installed() == "99.0.0":                         # written once the old one has closed and been replaced
            return True
        try:                                                # it can close and open again between two looks
            u = call("/api/state")["update"]
        except OSError:
            return False
        if [u["state"], u["text"]] not in seen:
            seen.append([u["state"], u["text"]])
            print(seen[-1], flush=True)
        if u["text"].startswith("Not updated"):
            raise SystemExit(u["text"])
        return False

    wait("the new version to be installed", updated)
    wait("the mixer to open again", lambda: call("/api/state")["update"]["on"])
    time.sleep(4)
    s = call("/api/state")
    assert not s["sound"] and "crashed" not in (s["note"] or ""), "it took the update for a crash"
    names = subprocess.run(["tasklist", "/FI", "IMAGENAME eq 0.05 Studio Mix Live.exe", "/FO", "CSV", "/NH"], capture_output=True, text=True).stdout
    assert names.count("0.05 Studio Mix Live.exe") == 2, "there should be the mixer and its watcher: " + names
    assert not leaked, "the key went to the download server"
    print("updated itself from", first, "to", installed())
    subprocess.run(["taskkill", "/IM", "0.05 Studio Mix Live.exe"], capture_output=True)
    wait("it to close", lambda: not (DATA / "running.json").exists(), 30)
    time.sleep(3)
    subprocess.run([str(APP.parent / "unins000.exe"), "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART"], check=True)


if __name__ == "__main__":
    main()
