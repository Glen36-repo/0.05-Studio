"""The Studio 192's own mixer, against a made-up one that talks like PreSonus's service does (docs/STUDIO192.md)."""
import json
import socket
import struct
import threading
import zlib
import pytest
from test_claude import Claude
from test_mixer import App

MAGIC = b"UC\x00\x01"


class Pretend192:
    def __init__(self):
        line = lambda n, name: {"values": {"username": f"{n} - {name}", "volume": 0.735, "mute": 0, "solo": 0, "pan": 0.5, "clip": 0, "48v": 0, "preampgain": 0.0, "resetEQDyn": 0, "link": 0,  # noqa: E731
                                           **{f"aux{i}": 0.735 for i in range(1, 9)}, **{f"aux{i}_pan": 0.5 for i in range(1, 9)}, **{f"assign_aux{i}": 1 for i in range(1, 9)}},
                                "children": {"comp": {"values": {"on": 0, "threshold": 1}}}}
        bus = lambda name: {"values": {"username": name, "volume": 0.735, "mute": 0, "pan": 0.5}}  # noqa: E731
        names = [f"Mic {i}" for i in range(1, 9)] + ["SPDIF 1", "SPDIF 2"] + [f"ADAT {i}" for i in range(1, 17)] + [f"DAW {i}" for i in range(1, 9)]
        mixes = ["Mix 1/2", "Mix 3/4", "Mix 5/6", "Mix 7/8", "ADAT 1/2", "ADAT 3/4", "ADAT 5/6", "ADAT 7/8"]
        self.tree = {"id": "Synchronize", "children": {
            "line": {"children": {f"ch{i}": line(i, n) for i, n in enumerate(names, 1)}}, "aux": {"children": {f"ch{i}": bus(n) for i, n in enumerate(mixes, 1)}},
            "main": {"children": {"ch1": bus("Main")}}, "mixscene": {"values": {"mix01": 0}}, "permissions": {"values": {"secret": "1234"}},
            "global": {"values": {"samplerate": "44.1 kHz", "phones1_src": 0, "phones2_src": 0.125, "spdif_src": 1}}}, "shared": {"strings": []}}
        for i in (*range(9, 11), *range(27, 35)):                   # linked, and panned apart
            self.tree["children"]["line"]["children"][f"ch{i}"]["values"].update(link=1, pan=(i + 1) % 2)
        self.got, self.stuck, self.quiet, self.address, self.asked, self.live, self.calls = [], set(), False, 0x69, [], None, 0
        self.s = socket.create_server(("127.0.0.1", 0))
        self.port = self.s.getsockname()[1]
        threading.Thread(target=self.serve, daemon=True).start()

    def node(self, key):
        n = self.tree
        *path, name = key.split("/")
        for p in path:
            n = n["children"][p]
        return n["values"], name

    def value(self, key):
        v, name = self.node(key)
        return v[name]

    def serve(self):
        while True:
            try:
                c, _ = self.s.accept()
            except OSError:
                return
            self.calls += 1
            threading.Thread(target=self.talk, args=(c,), daemon=True).start()

    def talk(self, c):
        def send(code, data):
            c.sendall(MAGIC + struct.pack("<H", 6 + len(data)) + code + struct.pack("<H", to) + b"\x68\x00" + data)
        buf = b""
        try:
            while True:
                more = c.recv(65536)
                if not more:
                    return
                buf += more
                while len(buf) >= 6 and len(buf) >= 6 + struct.unpack_from("<H", buf, 4)[0]:
                    n = 6 + struct.unpack_from("<H", buf, 4)[0]
                    p, buf = buf[:n], buf[n:]
                    assert p[:4] == MAGIC and p[8:10] == b"\x68\x00"
                    to = struct.unpack_from("<H", p, 10)[0]
                    code, data = p[6:8], p[12:]
                    if code == b"JM":
                        assert struct.unpack_from("<I", data)[0] == len(data) - 4
                        q = json.loads(data[4:])
                        assert q["id"] == "Subscribe" and q["clientEncoding"] == 23117
                        send(b"JM", struct.pack("<I", 27) + b'{"id": "SubscriptionReply"}')
                        self.asked.append(to)
                        tree = {self.address: self.tree, 0x65: {"id": "UpdateMidiEndpoints"}, 0x67: self.live}.get(to)
                        if tree and not self.quiet:
                            z = zlib.compress(json.dumps(tree).encode())
                            whole = MAGIC + struct.pack("<H", 10 + len(z)) + b"ZM" + struct.pack("<H", to) + b"\x68\x00" + struct.pack("<I", len(z)) + z
                            for i in range(0, len(whole), 700):          # in bits, as a network does
                                c.sendall(whole[i:i + 700])
                    elif code == b"PV":
                        key, v = data[:-7].decode(), struct.unpack("<f", data[-4:])[0]
                        assert data[-7:-4] == b"\0\0\0"
                        assert to == self.address
                        self.got.append((key, v))
                        if key not in self.stuck:
                            d, name = self.node(key)
                            d[name] = v
                        send(b"PV", data)
        except OSError:
            pass


@pytest.fixture
def desk(tmp_path):
    d = Pretend192()
    a = App(tmp_path / "data", extra=("--desk192", str(d.port)))
    c = Claude(a.port)
    d.app, d.claude = a, c
    yield d
    c.close()
    a.kill()
    d.s.close()


def test_it_reads_the_192(desk):
    m = desk.claude.ok("get_192")
    assert [x["name"] for x in m["mixes"]][:2] == ["Mix 1/2", "Mix 3/4"] and len(m["inputs"]) == 34
    assert m["inputs"][0]["name"] == "1 - Mic 1" and m["inputs"][0]["fader"] == "0.0 dB" and m["inputs"][0]["48v"] is False and "48v" not in m["inputs"][28]
    assert m["phones_1"] == "Main Mix" and m["phones_2"] == "Mix 1/2" and m["spdif"] == "ADAT 7/8"
    one = desk.claude.ok("get_192", search="mic 1")
    assert all(x["setting"].startswith("line/ch1/") for x in one["settings"]) and not [x for x in one["settings"] if x["setting"].endswith("resetEQDyn")][0]["can_change"]
    assert desk.claude.ok("get_192", search="comp threshold")["how_many_match"] == 34
    assert "1234" not in json.dumps(desk.claude.ok("get_192", search="secret")) and desk.got == []


def test_it_changes_the_192_and_puts_it_back(desk):
    c = desk.claude
    r = c.ok("set_192", changes=[{"channel": "Mic 1", "control": "send mute", "mix": "Mix 1/2", "to": True}, {"channel": "daw 3", "control": "fader", "to": -9}, {"channel": "Mic 2", "control": "preamp", "to": 12},
                                 {"channel": "Main", "control": "mute", "to": True}, {"control": "phones 1", "to": "Mix 3/4"}, {"channel": "Mic 3", "control": "pan", "to": -1}, {"setting": "line/ch1/comp/threshold", "to": 0.5}])
    assert r["all_took"]
    v = desk.value
    assert v("line/ch1/assign_aux1") == 0 and v("line/ch29/volume") == pytest.approx(0.5) and v("line/ch2/preampgain") == pytest.approx(0.2)
    assert v("main/ch1/mute") == 1 and v("global/phones1_src") == pytest.approx(0.25) and v("line/ch3/pan") == 0 and v("line/ch1/comp/threshold") == 0.5
    assert "Studio 192" in desk.app.state()["claude"]["said"]
    c.ok("undo_192")
    assert v("line/ch1/assign_aux1") == 1 and v("line/ch29/volume") == pytest.approx(0.735) and v("line/ch2/preampgain") == 0 and v("main/ch1/mute") == 0 and v("line/ch1/comp/threshold") == 1
    assert "Nothing to undo" in c.no("undo_192")


def test_a_linked_pair_moves_together(desk):
    c, v = desk.claude, desk.value
    c.ok("set_192", changes=[{"channel": "DAW 3", "control": "send", "mix": "Mix 1/2", "to": -9}, {"channel": "DAW 6", "control": "mute", "to": True}, {"channel": "DAW 1", "control": "pan", "to": 0}, {"channel": "Mic 1", "control": "mute", "to": True}])
    assert v("line/ch29/aux1") == v("line/ch30/aux1") == pytest.approx(0.5) and v("line/ch31/mute") == v("line/ch32/mute") == 1
    assert v("line/ch27/pan") == 0.5 and v("line/ch28/pan") == 1 and v("line/ch2/mute") == 0
    c.ok("undo_192")
    assert v("line/ch30/aux1") == pytest.approx(0.735) and v("line/ch31/mute") == 0 and v("line/ch27/pan") == 0
    c.ok("set_192", changes=[{"setting": "line/ch33/mute", "to": 1}])       # by its full name, just that one
    assert v("line/ch34/mute") == 0


def test_it_finds_the_mixer_when_its_address_changes(desk):
    c = desk.claude
    c.ok("get_192")
    assert desk.asked == [0x69]
    desk.live = {"id": "Synchronize", "children": {k: desk.tree["children"][k] for k in ("line", "main")}}     # a StudioLive on the same PC isn't it
    for new in (0x66, 0x73):
        desk.address, desk.asked, desk.calls = new, [], 0
        assert c.ok("set_192", changes=[{"channel": "Mic 1", "control": "mute", "to": new == 0x66}])["all_took"]
        assert desk.value("line/ch1/mute") == (new == 0x66)
        assert desk.calls == 2                                      # one to look and change, one to check
        desk.asked = []
        c.ok("get_192")
        assert desk.asked == [new]                                  # it remembers


def test_louder_fades_up(desk):
    desk.claude.ok("set_192", changes=[{"channel": "Main", "control": "fader", "to": -96}])
    desk.got.clear()
    desk.claude.ok("set_192", changes=[{"channel": "Main", "control": "fader", "to": 0}])
    ups = [v for k, v in desk.got if k == "main/ch1/volume"]
    assert len(ups) > 20 and ups == sorted(ups) and ups[0] < 0.2 and ups[-1] == pytest.approx(0.735, abs=0.001)


def test_mistakes_change_nothing(desk):
    c = desk.claude
    good = {"channel": "Mic 1", "control": "mute", "to": True}
    for bad in ({"channel": "Tuba", "control": "mute", "to": True}, {"channel": "Mic 1", "control": "wobble", "to": 1}, {"channel": "Mic 1", "control": "send", "mix": "Mix 9", "to": 0}, {"channel": "Mic 1", "control": "fader", "to": "loud"},
                {"setting": "mixscene/mix01", "to": 1}, {"setting": "line/ch1/resetEQDyn", "to": 1}, {"setting": "line/ch1/volume", "to": 4}, {"setting": "nope", "to": 0}, {"control": "phones 1", "to": "Mars"}, {"channel": "Mic 1", "control": "mute", "to": 3}, {}):
        assert "Nothing was changed" in c.no("set_192", changes=[good, bad])
    c.no("set_192")
    assert desk.got == []
    desk.stuck.add("line/ch1/mute")
    r = c.ok("set_192", changes=[good])
    assert not r["all_took"] and "didn't take" in r["changes"][0]["problem"]


def test_lock_look_only_and_a_192_that_isnt_there(desk):
    c, a = desk.claude, desk.app
    mute = {"changes": [{"channel": "Mic 1", "control": "mute", "to": True}]}
    a.ok("lock", on=True)
    assert "locked" in c.no("set_192", **mute) and c.ok("get_192")
    a.ok("lock", on=False)
    a.ok("claude", on=False)
    assert "look only" in c.no("set_192", **mute) and "look only" in c.no("undo_192")
    a.ok("claude", on=True)
    desk.quiet = True
    assert "switched on" in c.no("get_192")
    assert desk.got == []


def test_a_pretend_mixer_leaves_the_real_one_alone(tmp_path):
    a = App(tmp_path / "data")
    c = Claude(a.port)
    try:
        assert "pretend" in c.no("get_192")
    finally:
        c.close()
        a.kill()
