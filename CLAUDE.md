# 0.05 Studio Mix Live: notes for Claude

Owner: Glen (bass, sound, lights). Plain, short Australian English on screen. The plan for all three programs is `claude/live-plugins-plan.md` in his BAND project.

## Rules that must not be loosened
- Sound is off when it opens, and after the sound card stops or changes. Only Glen turns it on. STOP always works, locked or not.
- Every output has a limit, and nothing over full scale or not a number ever leaves. New channels, sends and scenes never start louder than off.
- Nothing moves by itself yet. A scene shows what it will change first.
- A plugin that crashes or makes bad sound is switched off and its channel carries on.
- The screen is served to this PC only. Phones need a separate, limited way in.
- It never touches the Studio 192's own mixer or preamps.

## Layout
`src/Engine` the sound (no files, no screen), `src/Mixer` everything around it (card, plugins, scenes, undo, saving), `src/Plugins` finding VST3s in a separate copy of the program, `src/Server` the screen's way in, `src/Main` windows and options, `src/Pretend.h` made-up card and band, `web/` screen (no build step), `testplugins/` plugins that misbehave.

## Traps
- `Engine::process` runs on the audio thread: no locks, waiting or allocating. Shape changes go through `Mixer::change`, which hands over a new `Graph`.
- `slot->hold` before touching a plugin's settings or layout while the sound is running.
- Plugins open and close on the message thread only. Anything that might hold the last of one (an undo) goes in `gone` for the timer.
- A crashed plugin is never closed or asked anything again; `Slot::~Slot` leaks it on purpose.
- Call `getAvailableDeviceTypes()` before choosing a card, or nothing opens the second time the program runs.
- `mixer.lock` is held by the screen's requests: never load a plugin while holding it.
- Mix numbers in sends are positions in the list of mixes, so removing a mix shifts them. `remove` handles it.
- Plugins run inside this program. One that corrupts memory or crashes on its own thread can still take it down.

## Checks
`ninja -C build && ./build/EngineTests_artefacts/Release/EngineTests && python -m pytest -q tests`. Windows-only tests need the pretend ASIO driver (see the workflow).
