# 0.05 Studio Mix Live

The rehearsal mixer. The Studio 192's inputs come in over USB, go through FabFilter, Waves or any other VST3 plugins, and go back out as the main mix and a mix for each monitor.

One of three: **Auto Mix Live** (0.05-auto-mix) looks after the StudioLive 24R at gigs, **Studio Mix Live** (0.05-studio) is this, and the **Plugin Host** for gigs comes later.

## Using it the first time
1. In Universal Control, turn the Studio 192's own mixer down. Otherwise everyone hears everything twice.
2. Speakers down. Open the program. Setup should show the Studio 192.
3. Setup: play each instrument and check its bar moves. Tap Tone for each output to find its speaker.
4. Setup: Find plugins. Waves takes a few minutes the first time.
5. Faders start down. Bring a few up, tap TURN SOUND ON, then turn the speakers up slowly.

The sound is always off when it opens. STOP turns it off straight away.

## Not in this version
AUTO soundcheck, Learn, Analyse, splits, big knobs, phone mixes, recording. The Studio 192's preamps are still set in Universal Control.

## Building
CMake 3.22+ and Visual Studio 2022 with C++. `.github/workflows/build.yml` has every step, including the WebView2 package. On Linux it builds and runs with a pretend sound card: `cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && ninja -C build && python -m pytest tests`.

`--pretend` runs it with a made-up band. `--web web` serves the screen from the folder while it's being worked on.

Private, for the band. Uses JUCE (AGPLv3 or its own licence), Steinberg's ASIO SDK and VST3 SDK, and cpp-httplib (MIT): check their licences before giving it to anyone else. ASIO and VST are trademarks of Steinberg Media Technologies GmbH.
