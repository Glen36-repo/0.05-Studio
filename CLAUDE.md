# 0.05 Studio Mix Live: notes for Claude

Owner: Glen (bass, sound, lights). Plain, short Australian English on screen. The plan for all three programs is `claude/live-plugins-plan.md` in the band's Claude project.

## Rules that must not be loosened
- Sound is off when it opens, and after the sound card stops or changes. Only Glen turns it on, or Claude Desktop when they've asked it to. The one exception (Glen, 27/12/2026: "reopen should be live, and fade is nice"): opening again after a crash fades it back in if it was on, unless it crashed twice within ten minutes (`src/Again.cpp`). STOP always works, locked or not.
- Every output has a limit, the solo output included (Main's), and nothing over full scale or not a number ever leaves. New channels, sends and scenes never start louder than off.
- Faders move by themselves only while a soundcheck runs, 6 dB either way at most, and monitor sends only when a mix is built: by a soundcheck, from what Learn saved for it or else its recipe, or by a button. After that nothing does. Any feedback puts back everything that was turned up: full scale for half a second, or a howl (`levels::howl`: 12 dB up and steady to half a dB for 1.5 s, which is what a limit holding feedback looks like; not tried on the real thing). A scene shows what it will change first.
- A plugin that crashes or makes bad sound is switched off and its channel carries on.
- The screen is served to this PC only. Phones have a separate way in (`Server::phones`): off by default, home network only, one mix per key, nothing else. Don't add to it without Glen's OK.
- Claude Desktop may change everything (Glen, 26/12/2026: "Both mixers, everything"), only through `Mixer::claude` in `src/Claude.cpp`. That includes turning the sound on, output limits (never over -1), the sound card, patching, phones, deleting and saving over scenes. `do_action` passes the screen's own actions on by name, from the list `can`. Lock and Setup's switch stop it, and it can't work either of them. It never sees phone keys.
- With the sound on, `set_mix` goes 6 dB louder at most in any 10 seconds for each way to a speaker (a channel, its trim, its group and Main share one allowance; so do a send and that speaker), and a level that's off comes in at -20. An unmute fades in over 4 s; Undo, a scene and `do_action` fade up over 10 s whatever rose a long way; plugins and big knobs have no limit. Auto Mix Live's MCP is still read-only.
- The speakers are only switched when Glen presses it or asks Claude to (`Server::switchSpeakers`): on needs silence, off fades first and leaves the sound off. What gets switched is Home Assistant's job, so no device names here. The webhook address is a password: only in `speakers.json`, home network only, never in state, logs, tests or the repo.
- It updates only when Glen presses Update, never with the sound on or recording, and Claude can't do it (`src/Update.cpp`). The repo is public (Glen, 27/12/2026), so there's no key: never put one, or anything else private, in the code, tests, logs or commits. Auto Mix Live and DMX Suite share the design and the mutex idea, so change them together.
- Only Claude Desktop changes the Studio 192's own mixer, through `src/Desk192.cpp` (Glen, 27/12/2026: everything, 48V and preamps included). Nothing in the program does it by itself. Louder fades up, every change is read back, and `undo_192` puts it back. What isn't understood is left alone (docs/STUDIO192.md). A pretend mixer never reaches the real one.

- The Plugin Host (`app::host`, `Mixer::host`, `Engine::racks`) keeps all of the above: sound off when it opens, a limit on every way back (-1 to start with), dead plugins off and the dry vocal carrying on. Two racks never share a way back to the desk. Nothing in it mixes, and Claude, phones, the speakers and the Studio 192's mixer stay out of it until Glen asks. The band's tablet is let in (Glen, 28/12/2026) through `src/Tablet`: off by default, home network only, a PIN that works once, keys kept as hashes, and only what `Tablet::press` lists. Studio Mix Live hasn't got it.
- The Plugin Host times its own USB delay (Glen, 29/12/2026, `Mixer::startDelay`): only when the button is pressed, only with the sound off, a tenth of a second of noise at -30 dB down one rack's way back. Nothing is changed by it but the Delay figure.
- Tuning (`src/Tuning.cpp`) plays its test sound only with the sound off, through one output, from -42 dB and never over -18 or that speaker's limit. `Engine::runProbe` fades it out by itself if the sound comes on. While it runs nothing else starts (`Mixer::act`). A suggestion does nothing until Use it. Suggested lifts are 3 dB at most, by hand 6.

## Layout
`src/Engine` the sound (no files, no screen), `src/Mixer` everything around it (card, plugins, scenes, undo, saving), `src/Auto` soundcheck, monitors, knobs, phones and recording inside the mixer, `src/Soundcheck` + `src/Levels.h` the sums (no JUCE, no clock: test with made-up bands), `src/Tune` the speaker tuning sums (no JUCE), `src/Tuning` tuning inside the mixer, `src/Tape` recording, `src/Mcp` Claude Desktop's side (a second copy run with `--mcp`, JSON over stdio), `src/Claude` what it may do, `src/Desk192` the Studio 192's own mixer and `src/Speakers` the webhook to Home Assistant (both on the server's threads, never the message thread), `src/Startup.h` opening with Windows, `src/Again` opening again after a crash, `src/Reduction` how far a compressor turns down, `src/Clock.h` spotting lost sound from when blocks turn up (no JUCE), `src/Pc` how busy the PC is, `src/PcSound` a copy of what Windows is playing (on its own thread) and `src/PcFeed.h` getting it from Windows' clock to the card's (no JUCE), `src/Plugins` finding VST3s in a separate copy of the program, `src/Server` the screen's way in, `src/Tablet` the tablet's way into the Plugin Host, `src/Main` windows and options, `src/Pretend.h` made-up card and band, `web/` screen (no build step), `testplugins/` plugins that misbehave, and a pretend WaveShell.

The Plugin Host is its own program, for gigs (Glen, 28/12/2026: "I thought plugin host was going to be its own program?"), built from the same code with `PLUGIN_HOST=1`. `src/Which.h` has what differs: name, settings folder, ports from 8805, installer, release tag. `studio-mix.iss` makes both installers (`/DHost`). Both can be installed and open at once, so nothing may be shared between them on the PC. Its racks are `Strip::input`s with an `out`, and there are no FX, mixes or Main (`graph().fx` and `.mixes` are empty, so never index them by `numFx`). Its screens are the ones named in `HOST` in `web/app.js`.

## Traps
- On the fly, `Soundcheck::follow` works everything out again twice a second and `Mixer::followMonitors` moves the sends once a second. The 0 line comes from where the faders started, or they'd chase their own moves.
- `learned` (what Learn found) is never changed in place: clone it, change the copy, put it back. It's kept with `targets` everywhere: scenes, undo (`undoTargets`), the saved mix. Anything from a file goes through `tidyLearned`.
- `Engine::process` runs on the audio thread: no locks, waiting or allocating. Shape changes go through `Mixer::change`, which hands over a new `Graph`.
- `slot->hold` before touching a plugin's settings or layout while the sound is running.
- `Server` calls `Mixer::tryFirst` before `addPlugin`, `retryPlugin` and Claude's `add_plugin`: a separate copy of the program (`src/Trial`) opens the plugin first. Saved mixes and chains skip it and rely on `opening.txt`.
- `cmake/juce-fixes.cmake` patches JUCE as it's downloaded, so WaveShell opens the right plugin and Waves 9.92 isn't started 2,080 times. A local copy of JUCE (`FETCHCONTENT_SOURCE_DIR_JUCE`) misses it. At JUCE 9.0.2 or later take out the first fix, not the second.
- `running.json` means the program is open: it's deleted on the way out, and a second copy (`--watch`) opens the mixer again if it's still there when the first ends. Task Manager and PowerShell's exit codes (1 and -1) count as closing it. Tests need `--reopen` to switch it on.
- Never put a plugin's interface in a nameless namespace: GCC works out nothing can be one and ends the program when it's called.
- Plugins open and close on the message thread only. Anything that might hold the last of one (an undo) goes in `gone` for the timer.
- A crashed plugin is never closed or asked anything again; `Slot::~Slot` leaks it on purpose.
- Call `getAvailableDeviceTypes()` before choosing a card, or nothing opens the second time the program runs.
- `mixer.lock` is held by the screen's requests: never load a plugin while holding it.
- Mix numbers in sends are positions in the list of mixes, so removing a mix shifts them. `remove` and its undo handle it. Scenes keep sends by mix id (`sendsBy`) for the same reason.
- `Param::set` with the same value, glide and start is ignored. To slow something already on its way, set the same value with a new glide.
- Lock is checked in `Server` for `/api/set` and `/api/do` (`worksWhenLocked` lists what still works), not only on the screen. Phones aren't locked.
- What `state()` sends is read after `mixer.lock` is let go: clone anything that's changed in place (finds, a scene's ticks, the list of recordings).
- Plugins run inside this program. One that corrupts memory or crashes on its own thread can still take it down.

- JUCE's `var[i]` crashes on something that isn't a list. Use `json::nth`.
- A slot's `lane`: 0 before the split, 1 and 2 its sides, 3 after. The chain stays sorted by it. Undo a chain with `shapeOf` / `putShape`, not the chain alone.
- `Mixer::mindCard` looks for a card that's off or has gone, every 5 to 30 s. A file called `card-off` in a pretend mixer's folder switches its card off.
- Clicks are lost if the screen redraws between press and release: `held` stops that.
- Instruments are averaged over 0.4 s before the soundcheck sees them, or drums never count as playing.

- The PC's own sound is input `pcIn` (100), past any sound card's. A channel on it is music, not one of the band: `Strip::fromPc` keeps it out of the soundcheck, Learn, howl spotting and the recordings of inputs. The Studio 192's ASIO driver blocks Windows sound while it's open (tried 28/12/2026), which is why. Never listen to it with a Windows Audio card: the mixer's own sound is in there and would feed back. A file called `pc-on` in a pretend mixer's folder plays a tone.
- A speaker's EQ is `Node::tuning`, never changed once handed over: make a new `Tuning` and call `putTuning`. It runs after Main's copy for recording and before the fader and limit.
- A file called `room-on` in a pretend mixer's folder quietens the band and lets the mics hear the speakers.
- The page is drawn again whenever something changes, so a file picker can't be on it: make one when it's needed.

## Licence
AGPLv3 only, because JUCE is used under the AGPLv3 and ASIO and VST3 under the GPLv3. Anything added has to fit with that, and goes in THIRD-PARTY.txt. Keep the link to the code on the phone page and in Setup.

## Releases
Set VERSION and CHANGELOG on a branch, and once that's green merge it into main with Glen's OK. The workflow tests it all again and, if that version isn't out yet, publishes the release that the Update button finds (Glen, 27/12/2026: "GitHub publishes them itself"). The Plugin Host has its own HOST_VERSION and HOST-CHANGELOG.md, and its releases are tagged `host-v`. A change to shared code that matters to both needs both versions raised.

## Checks
`ninja -C build && ./build/EngineTests_artefacts/Release/EngineTests && ./build/SoundcheckTests && ./build/TuneTests && python -m pytest -q tests`. `python tools/hammer.py` makes random changes for a couple of minutes. `tests/test_host.py` is the Plugin Host. Windows-only tests need the pretend ASIO driver (see the workflow).
