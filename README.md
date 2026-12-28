# 0.05 Studio Mix Live

The rehearsal mixer. The Studio 192's inputs come in over USB, go through FabFilter, Waves or any other VST3 plugins, and go back out as the main mix and a mix for each monitor.

One of three: **Auto Mix Live** (0.05-auto-mix) looks after the StudioLive 24R at gigs, **Studio Mix Live** (0.05-studio) is this, and the **Plugin Host** for gigs is built from the same code, as its own program.

## Using it the first time
1. In Universal Control, turn the Studio 192's own mixer down. Otherwise everyone hears everything twice.
2. Speakers down. Open the program. Setup should show the Studio 192.
3. Setup: play each instrument and check its bar moves. Tap Tone for each output to find its speaker.
4. Setup: Find plugins. Waves takes a few minutes the first time.
5. Faders start down. Bring a few up, tap TURN SOUND ON, then turn the speakers up slowly.

The sound is always off when it opens. STOP turns it off straight away.

## AUTO
Bring the faders up roughly, then AUTO > START and play. It listens to each part after its plugins and slowly corrects the faders, 6 dB at most, and the monitor mixes while you play. It locks once the mix has settled. Step by step calls people up one at a time instead. Undo puts everything back. Learn saves the mix you have, monitors too, for the scene you're in. What it learned is on the same screen, for the PA and each monitor, and you can touch any of it up. A monitor that hasn't been learned is built from its Auto recipe.

## Spotify and other PC sound
While the mixer is open, the Studio 192 takes no other sound from the PC. Setup > Inputs > **Add PC sound** puts whatever Windows is playing on its own channel, with a fader, mute and monitor sends. Its fader starts down, and like everything else it's only heard with the sound on. It takes the sound going to Windows' main output, so an app set to an output of its own isn't in it. AUTO and Learn leave it alone, and it's only recorded as part of the main output.

## Tune
Turn the sound off, plug a measuring mic into a spare input with 48V on, and pick that input on Tune. Pick a speaker, put the mic where people listen, and Measure. Do three or four spots, look over the EQ it suggests, then Use it. **Find ringing** needs no extra mic: leave the singers' mics on their stands, switched on. Before the sound goes back on, turn 48V off and plug back in whatever the mic replaced.

## Phones
Monitors > Phones, then each person scans their own code on the same Wi-Fi. A phone can only change its own monitor. The installer lets it through Windows Firewall, for the local network only.

## Recordings
Every input, the main output, or both: pick on Record. Kept in Music, 0.05 Studio Mix Live, a folder for each, until you pick another folder there. The band's mics are off while one plays back, and AUTO works on it too.

## Speakers
Setup takes the address of a Home Assistant webhook, like `http://homeassistant.local:8123/api/webhook/...`. On and Off then show at the top of the screen. It sends `{"speakers": "on"}` or `{"speakers": "off"}`, and an automation in Home Assistant does the switching.

## If it crashes
It opens again by itself with the last mix, and the sound fades back in if it was on. Twice within ten minutes and the sound stays off until you turn it on. Close it from its window and it stays closed.

## Updates
Setup shows when there's a newer version, and one button installs it, with the sound off.

## Claude
Tick it in the installer, then restart Claude Desktop. Ask things like "turn Jamie's guitar down a bit in Stew's monitor" or "what's Pro-Q doing on my bass?". Claude can't hear: it goes by levels, names and numbers, and what you tell it. It can change everything, the sound and output limits included. Setup has a switch to make it look only, and Lock stops it too.

## Not in this version
The room mic and FOH level step that Auto Mix Live has, as the Studio 192 has no input left for a mic. A foot pedal. The Studio 192's own mixer and preamps aren't on the screen: set them in Universal Control, or ask Claude.

## The Plugin Host
Plugins on the desk's vocals at a gig, like Waves SuperRack Performer. It's its own program, with its own installer and updates, and sits beside Studio Mix Live. Each vocal comes off the StudioLive 24R by USB, goes through its plugins, and goes back on a spare channel, and the desk mixes it. Setup lists what to set on the desk. It has its own settings, in `%LOCALAPPDATA%\0.05 PLUGIN HOST`, and the sound starts off there too. If the PC dies, put the vocals' own channels back in Main on the desk.

## Building
CMake 3.22+ and Visual Studio 2022 with C++. `.github/workflows/build.yml` has every step, including the WebView2 package. On Linux it builds and runs with a pretend sound card: `cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && ninja -C build && python -m pytest tests`.

`--pretend` runs it with a made-up band, and the Plugin Host with a made-up desk. `--web web` serves the screen from the folder while it's being worked on.

## Licence
Copyright (C) 2026 0.05 (The Point 0 Five). Free software under the GNU Affero General Public License, version 3 only: see [LICENSE](LICENSE). It comes with no warranty. It uses JUCE (AGPLv3), Steinberg's ASIO and VST3 SDKs (GPLv3), cpp-httplib and qrcode-generator (MIT) and more, all in [THIRD-PARTY.txt](THIRD-PARTY.txt). It isn't made or approved by PreSonus, Waves, FabFilter or Steinberg. ASIO and VST are trademarks of Steinberg Media Technologies GmbH.
