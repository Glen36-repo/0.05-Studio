"""Claude's tools, asked the way Claude Desktop asks: a second copy of the program, talking JSON over its input and output."""
import json
import os
import subprocess
import time
import pytest
from test_mixer import EXE, WIN, app, scanned  # noqa: F401


class Claude:
    def __init__(self, port, env=None):
        cmd = [str(EXE), "--mcp", "--port", str(port)]
        self.p = subprocess.Popen(cmd if WIN else ["xvfb-run", "-a", *cmd], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=env)
        self.n = 0
        r = self.ask("initialize", protocolVersion="2025-06-18", capabilities={}, clientInfo={"name": "test", "version": "1"})
        assert r["result"]["serverInfo"]["name"] == "0.05-studio-mix" and r["result"]["protocolVersion"] == "2025-06-18"
        self.write({"jsonrpc": "2.0", "method": "notifications/initialized"})

    def write(self, m):
        self.p.stdin.write((json.dumps(m, ensure_ascii=False) + "\n").encode())
        self.p.stdin.flush()

    def ask(self, method, **params):
        self.n += 1
        self.write({"jsonrpc": "2.0", "id": self.n, "method": method, "params": params})
        r = json.loads(self.p.stdout.readline())
        assert r["id"] == self.n, r
        return r

    def call(self, tool, **args):
        r = self.ask("tools/call", name=tool, arguments=args)["result"]
        text = r["content"][0]["text"]
        return (False, text) if r["isError"] else (True, json.loads(text))

    def ok(self, tool, **args):
        ok, a = self.call(tool, **args)
        assert ok, a
        return a

    def no(self, tool, **args):
        ok, a = self.call(tool, **args)
        assert not ok, a
        return a

    def close(self):
        self.p.stdin.close()
        assert self.p.wait(10) == 0


@pytest.fixture
def claude(app):  # noqa: F811
    c = Claude(app.port)
    yield c
    c.close()


def moves(*m):
    return [dict(zip(("channel", "control", "to", "monitor"), x)) for x in m]


def test_it_speaks_the_language(app, claude):  # noqa: F811
    tools = {t["name"]: t for t in claude.ask("tools/list")["result"]["tools"]}
    assert len(tools) == 29 and tools["set_mix"]["inputSchema"]["required"] == ["changes"] and tools["get_mix"]["annotations"]["readOnlyHint"] and not tools["set_mix"]["annotations"]["readOnlyHint"]
    assert claude.ask("ping")["result"] == {}
    assert claude.ask("resources/list")["error"]["code"] == -32601
    assert claude.ask("tools/call", name="format_disk", arguments={})["error"]["code"] == -32602
    claude.p.stdin.write(b"rubbish\n")
    claude.p.stdin.flush()
    assert json.loads(claude.p.stdout.readline())["error"]["code"] == -32700


def test_it_sees_the_mix_but_no_phone_keys(app, claude):  # noqa: F811
    m = claude.ok("get_mix")
    assert [c["name"] for c in m["channels"]][:3] == ["STEW", "CHRIS", "JAMIE"] and m["you_can_change_things"] and not m["sound_is_on"]
    mon = claude.ok("get_monitors")
    assert mon[0]["name"] == "STEW" and mon[0]["their_own"] == ["STEW"]
    keys = [x["key"] for x in app.state()["mixes"]]
    assert not any(k in json.dumps([m, mon]) for k in keys)
    levels = claude.ok("get_levels", seconds=2)
    bass = next(x for x in levels["levels"] if x["name"] == "BASS")
    assert -40 < bass["in_dbfs"] < 0 and levels["dropouts"] is not None and 0 < levels["load_percent"] <= levels["slowest_block_percent"]


def test_louder_goes_up_a_bit_at_a_time_and_quieter_goes_straight_there(app, claude):  # noqa: F811
    claude.ok("set_mix", changes=moves(("BASS", "fader", -20), ("Jamie gtr", "pan", -0.5), ("STEW", "reverb", -12), ("BASS", "monitor", -25, "Chris")))
    b = app.strip("ch6")
    assert b["fader"] == -20 and b["sends"][1] == -25 and app.strip("ch4")["pan"] == -0.5 and app.strip("ch1")["fx"][0] == -12
    app.set(main__fader=-10)
    app.ok("sound", on=True)
    a = claude.ok("set_mix", changes=moves(("BASS", "fader", 0)))
    assert app.strip("ch6")["fader"] == -14 and "Held" in a[0]
    claude.ok("set_mix", changes=moves(("BASS", "fader", 0)))
    assert app.strip("ch6")["fader"] == -14                 # asking again doesn't get round it
    claude.ok("set_mix", changes=moves(("DRUMS", "fader", 6), ("DRUMS", "fader", 6)))
    assert app.strip("ch7")["fader"] == -20                 # nor twice in one go
    claude.ok("set_mix", changes=moves(("BASS", "fader", -30)))
    assert app.strip("ch6")["fader"] == -30
    claude.ok("set_mix", changes=moves(("STEW", "speaker", 99)))
    assert app.state()["mixes"][0]["fader"] == 6 and app.strip("ch1")["fader"] == -100
    assert "STEW's speaker" in app.state()["claude"]["said"]
    claude.ok("undo")
    assert app.state()["mixes"][0]["fader"] == 0


def test_it_can_turn_the_sound_on_and_off_but_not_past_the_lock(app, claude):  # noqa: F811
    app.ok("sound", on=True)
    app.ok("lock", on=True)
    assert "locked" in claude.no("set_mix", changes=moves(("BASS", "fader", -20)))
    claude.ok("stop_sound")
    assert not app.state()["sound"]
    assert "locked" in claude.no("turn_sound_on") and "locked" in claude.no("do_action", action="addChannel", **{"with": {"name": "KEYS"}})
    app.ok("lock", on=False)
    for a in ("lock", "claude", "sound", "undo", "goScene", "addPlugin", "nonsense"):
        assert "No action" in claude.no("do_action", action=a, **{"with": {"on": False}})
    assert not app.state()["sound"]
    claude.ok("turn_sound_on")
    assert app.state()["sound"] and app.state()["claude"]["said"] == "turned the sound on"


def test_it_changes_the_setup(app, claude):  # noqa: F811
    def do(action, who="", monitor=False, **w):
        return claude.ok("do_action", action=action, who=who, monitor=monitor, **{"with": w})
    claude.ok("set_mix", changes=moves(("MAIN", "limit", -6), ("BASS", "solo", True), ("BASS", "plugins off", True), ("STEW", "limit", -12)))
    s = app.state()
    assert s["main"]["ceiling"] == -6 and s["mixes"][0]["ceiling"] == -12 and app.strip("ch6")["solo"] and app.strip("ch6")["dry"]
    claude.ok("set_mix", changes=moves(("MAIN", "limit", 5)))
    assert app.state()["main"]["ceiling"] == -1             # never above the top of the scale
    do("addChannel", name="KEYS")
    do("edit", "KEYS", **{"in": 9, "part": "o"})
    keys = [c for c in claude.ok("get_setup")["channels"] if c["name"] == "KEYS"][0]
    assert keys["in"] == 9
    do("edit", "STEW", monitor=True, out=5)
    assert app.state()["mixes"][0]["out"] == 5 and app.state()["mixes"][0]["name"] == "STEW"
    do("remove", "KEYS")
    assert "KEYS" not in [c["name"] for c in app.state()["inputs"]]
    claude.ok("undo")
    assert "KEYS" in [c["name"] for c in app.state()["inputs"]]
    do("tempo", bpm=128)
    assert app.state()["bpm"] == 128 and "40 to 240" in claude.no("do_action", action="tempo", **{"with": {"bpm": 900}})
    claude.ok("save_scene", name="Pub")
    claude.ok("set_mix", changes=moves(("BASS", "fader", -20)))
    do("saveScene", "pub")
    assert len(app.state()["scenes"]) == 1 and claude.ok("preview_scene", scene="Pub") == []
    do("editScene", "Pub", ticks=[{"strip": "BASS", "col": "fader", "on": False}])
    assert app.state()["scenes"][0]["ticks"]["ch6"]["fader"] is False
    do("deleteScene", "Pub")
    assert app.state()["scenes"] == [] and "No scene" in claude.no("do_action", action="deleteScene", who="Pub")
    assert '"key"' not in json.dumps(claude.ok("get_setup"))    # phones' keys stay on the screen
    for bad in ({"action": "edit", "who": "TUBA"}, {"action": "copyMix", "who": "STEW", "with": {"to": "Bob"}}, {"action": "movePlugin", "who": "p999"}, {"action": "remove", "who": "MAIN"}, {}):
        claude.no("do_action", **bad)


def test_what_it_does_to_the_card_leaves_the_sound_off(app, claude):  # noqa: F811
    claude.ok("turn_sound_on")
    claude.ok("do_action", action="card", **{"with": {"buffer": 128}})
    assert not app.state()["sound"] and app.state()["card"]["buffer"] == 128


def test_look_only(app, claude):  # noqa: F811
    app.ok("claude", on=False)
    time.sleep(2.5)
    app.kill()
    app.start()                                             # it's remembered
    assert not claude.ok("get_mix")["you_can_change_things"]
    for t, a in (("set_mix", {"changes": moves(("BASS", "fader", -20))}), ("undo", {}), ("save_scene", {"name": "X"}), ("record", {"to": "start"}), ("soundcheck", {"to": "start"})):
        assert "look only" in claude.no(t, **a)
    assert app.strip("ch6")["fader"] == -100


def test_it_adjusts_a_plugins_own_settings(app, claude):  # noqa: F811
    assert claude.ok("find_plugins", search="zero kit")["plugins"][0]["name"] == "Test Kit"
    r = claude.ok("add_plugin", channel="BASS", plugin="test kit")
    assert r["on"]
    s = claude.ok("get_plugin_settings", plugin=r["plugin"])
    assert [x["name"] for x in s["settings"]][:2] == ["Mode", "Level"] and s["on"] == "BASS"
    loud = app.out("ch6")
    d = claude.ok("set_plugin_settings", plugin=r["plugin"], settings=[{"name": "level", "to": "0.5"}])
    assert float(d[0]["now"]) == pytest.approx(0.5, abs=0.01) and app.out("ch6") == pytest.approx(loud - 6, abs=1)
    assert "0 to 1" in claude.no("set_plugin_settings", plugin=r["plugin"], settings=[{"name": "Level", "to": 1.5}])
    assert "no setting called" in claude.no("set_plugin_settings", plugin=r["plugin"], settings=[{"name": "Level", "to": 0.9}, {"name": "Wobble", "to": 0.1}])
    assert app.out("ch6") == pytest.approx(loud - 6, abs=1)
    claude.ok("undo")
    assert app.out("ch6") == pytest.approx(loud, abs=1)
    claude.ok("switch_plugin", plugin=r["plugin"], to="off")
    assert not app.strip("ch6")["plugins"][0]["on"]
    claude.ok("switch_plugin", plugin=r["plugin"], to="remove")
    assert app.strip("ch6")["plugins"] == [] and "took out Test Kit" in app.state()["claude"]["said"]


def test_scenes_targets_and_mistakes(app, claude):  # noqa: F811
    claude.ok("set_mix", changes=moves(("BASS", "fader", -10)))
    claude.ok("save_scene", name="Pub")
    assert "already" in claude.no("save_scene", name="pub")
    claude.ok("set_mix", changes=moves(("BASS", "fader", -20)))
    assert claude.ok("preview_scene", scene="Pub")[0]["to"] == -10
    claude.ok("switch_scene", scene="pub")
    assert app.strip("ch6")["fader"] == -10
    claude.ok("set_target", channel="BASS", to=-6)
    claude.ok("set_monitor_recipe", monitor="CHRIS", part="me", to=8)
    assert app.strip("ch6")["target"] == -6 and app.state()["mixes"][1]["recipe"]["me"] == 8
    assert "STEW, CHRIS" in claude.no("set_mix", changes=moves(("KEYS", "fader", -10)))
    for bad in ({}, {"changes": []}, {"changes": [{}]}, {"changes": moves(("BASS", "fader", "loud"))}, {"changes": moves(("BASS", "monitor", 0, "Bob"))}):
        claude.no("set_mix", **bad)
    claude.no("set_plugin_settings", plugin="p999", settings=[{"name": "x", "to": 0}])
    claude.no("set_big_knob", channel="BASS", knob="BOOM", to=1)
    assert app.strip("ch6")["fader"] == -10


def test_touches_up_what_was_learned(app, claude):  # noqa: F811
    from test_mixer import UP
    app.set(**UP, ch1__send__0=-8)
    who = app.state()["mixes"][0]["name"]
    assert claude.ok("get_monitors")[0]["learned_sends_db"] is None
    assert app.wait(lambda: app.do("learn")["ok"], 40)
    assert claude.ok("get_monitors")[0]["learned_sends_db"][app.strip("ch1")["name"]] == -8
    claude.ok("do_action", action="learnedSend", who=who, **{"with": {"strip": app.strip("ch1")["name"], "to": -6}})
    assert claude.ok("get_monitors")[0]["learned_sends_db"][app.strip("ch1")["name"]] == -6 and app.strip("ch1")["sends"][0] == -8
    claude.ok("do_action", action="forgetMix", who=who)
    assert claude.ok("get_monitors")[0]["learned_sends_db"] is None


def test_says_so_when_the_mixer_isnt_open():
    c = Claude(8999)
    assert "isn't open" in c.no("get_mix")
    c.close()


def test_adds_itself_to_claude_desktop_and_comes_out_again(tmp_path):
    home = tmp_path / ("Claude" if WIN else ".config/Claude")
    env = {**os.environ, "APPDATA": str(tmp_path), "HOME": str(tmp_path), "XDG_CONFIG_HOME": str(tmp_path / ".config")}
    if WIN:
        pytest.skip("the installer's own test does this on Windows")
    home.mkdir(parents=True)
    f = home / "claude_desktop_config.json"
    was = {"mcpServers": {"dmx-suite": {"command": "C:\\keep me.exe", "args": ["é"]}}, "other": {"n": 1}}
    f.write_text(json.dumps(was))

    def run(arg):
        return subprocess.run(["xvfb-run", "-a", str(EXE), arg], env=env, timeout=30).returncode

    assert run("--claude-setup") == 0
    now = json.loads(f.read_text())
    assert now["mcpServers"].pop("0.05-studio-mix") == {"command": str(EXE), "args": ["--mcp"]} and now == was
    assert run("--claude-remove") == 0 and json.loads(f.read_text()) == was
    f.write_text("{broken")
    assert run("--claude-setup") == 1 and f.read_text() == "{broken"


def test_louder_cant_be_got_round(app, claude):  # noqa: F811
    app.set(ch1__fader=-20, ch6__fader=-20, main__fader=-10, group__0=-6, ch7__fader=-3, ch7__mute=1)
    app.ok("sound", on=True)
    # a channel, its group and Main are one way to the speakers, so they share the 6 dB
    a = claude.ok("set_mix", changes=moves(("STEW", "fader", 0), ("Vocals", "fader", 0), ("MAIN", "fader", 0)))
    assert app.strip("ch1")["fader"] == -14 and app.state()["groups"][0]["level"] == -6 and app.strip("main")["fader"] == -10 and all("Held" in x for x in a)
    # an unmute isn't refused, it fades in
    a = claude.ok("set_mix", changes=moves(("DRUMS", "mute", False)))
    assert not app.strip("ch7")["mute"] and "fading in" in a[0]
    # down and back with Undo comes up as a fade, and says so
    claude.ok("set_mix", changes=moves(("DRUMS", "fader", -60)))
    assert "fading up" in claude.ok("undo") and app.strip("ch7")["fader"] == -3
    # waiting out the clock: a small move, then the rest at the end of its ten seconds, then asking again just after
    time.sleep(10.5)
    claude.ok("set_mix", changes=moves(("BASS", "fader", -19.9)))
    time.sleep(9)
    claude.ok("set_mix", changes=moves(("BASS", "fader", 0)))
    assert app.strip("ch6")["fader"] == pytest.approx(-14, abs=0.01)
    time.sleep(1.5)
    claude.ok("set_mix", changes=moves(("BASS", "fader", 0)))
    assert app.strip("ch6")["fader"] < -13.5


def test_a_scene_fades_up_what_rises_a_long_way(app, claude):  # noqa: F811
    app.set(ch6__fader=0, main__fader=-10)
    claude.ok("save_scene", name="Loud")
    app.set(ch6__fader=-40)
    app.ok("sound", on=True)
    assert "fading up" in claude.ok("switch_scene", scene="Loud") and app.strip("ch6")["fader"] == 0
    time.sleep(1.5)
    early = max(app.meters()["strips"]["main"][2:4])
    assert app.out("main", 2) > early + 6                    # still on its way up a second and a half in


def test_it_hears_how_far_a_compressor_turns_down(app, claude):  # noqa: F811
    kit = app.ok("addPlugin", id="ch6", plugin=app.plugin("Test Kit"))["slot"]
    app.ok("addPlugin", id="ch6", plugin=app.plugin("Test Stereo"))
    app.ok("turn", id=kit, index=1, to=0.25)                # level 0.5, which is 6 dB down
    assert app.wait(lambda: app.meters()["less"] == {kit: -6.0})
    assert [p["says"] for p in app.strip("ch6")["plugins"]] == [True, False]
    bass = next(x for x in claude.ok("get_levels", seconds=1)["levels"] if x["name"] == "BASS")
    assert bass["gain_reduction"] == [{"plugin": "Test Kit", "id": kit, "most_db": -6.0, "average_db": -6.0}]
    app.set(**{f"slot__{kit}__on": 0})
    assert app.wait(lambda: app.meters()["less"] == {})
