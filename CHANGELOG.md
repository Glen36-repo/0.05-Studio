# Changes

## 0.13.1
- Cancel works in the small windows while the box is empty. On a channel that was off, "Level in dB" asked for a number and wouldn't close (Glen, 28/12/2026).
- Tap a name under the output faders on Mix to mute that output on its own: Main or any monitor. It goes red, and another tap brings it back. Main's plugins are in the Rack, and a monitor's mix is in Monitors.
- With Main muted, a recording of the main output is silent too.
- Tap the light beside a plugin's name on Mix to switch it off or on. It keeps its place and its settings. The name still opens its window.
- Ctrl and click a fader or pan sets it to 0 dB, or the centre (Glen, 28/12/2026).

## 0.13.0
**A nicer look** (Glen, 28/12/2026), on every screen.
- Metal faders, metal knobs, and strips tinted in each part's colour, with the name on a plate at the bottom. Tap the name for its plugins, as before.
- Meters go from green through yellow to orange and red, with their own scale beside them and a line that hangs at the peak. Faders have more marks.
- Pan on Mix is a round knob, lit from the middle. Drag it sideways or up and down, and double-click for the centre.
- A light on each plugin shows if it's on.
- In a short window the mutes and names stay in sight, and the plugin list scrolls.
- The program brings its own lettering (Inter and JetBrains Mono), so it looks the same on every PC.
- Nothing about the sound has changed. The phone page looks the same as before.

## 0.12.0
**PC sound: Spotify and anything else Windows plays, on its own channel** (Glen, 28/12/2026).
- While the mixer is open the Studio 192 takes no other sound from the PC, so Spotify was silent. Setup > Inputs > Add PC sound gives it a stereo channel with a fader, mute, plugins, and a send to each monitor.
- Its fader and sends start off, and it's only heard with the sound on.
- It follows whichever output Windows is using. An app set to an output of its own isn't in it.
- AUTO, Learn and Analyse leave it alone. Recording every input leaves it out, and recording the main output has it in.
- It needs an ASIO sound card. On Windows' own drivers it would feed back, so there it stays silent and says so.
- Not tried yet with Spotify on the real Studio 192.
- Updates: it picks the highest version, whatever order GitHub lists them in.

## 0.11.0
**A health bar along the top** (Glen, 28/12/2026), on every screen.
- How much of its time the PC is using for the sound, on average, with a white line at the slowest moment since Reset. Over 100% is a dropout.
- How busy the whole PC is, and its memory, with every program counted.
- Dropouts, counted three ways, so you can tell where a click came from. **In**: sound from the card that never arrived. **Out**: sound that got back to the card too late. **Plugins**: the plugins took too long. Slow plugins usually put one on Out as well.
- Reset starts the peak and the counts again, and works when it's locked. So does turning the sound on, or changing the card.
- In and Out are worked out from when each block of sound turns up, as the sound card's driver doesn't say. Not tried yet on the real Studio 192.
- It takes over from Load at the top and Dropouts in Setup. Claude can read the counts too.
- The mixer keeps looking for updates while it's open, every four hours. Before, it only looked once, after opening.

## 0.10.0
**Tune: even out each speaker** (Glen, 27/12/2026). A new screen, for each side of Main and each monitor.
- **Tone**: plays a test sound through one speaker, listens with the tuning mic, and suggests an EQ. Measure a few spots and it averages them. It mostly turns down what's too loud: a lift is 3 dB at most and never narrow, and nothing is lifted where the speaker doesn't play. Load the mic's own .txt file to make the top end right.
- **Ringing**: the same sound, heard by the singers' own mics. It works out which frequency would feed back first and how far off it is, and suggests notches, all without it feeding back. It follows the faders. Plugins aren't counted.
- Nothing changes until you press Use it. Every band can be changed by hand first or after, switched off, or undone. Check it with the mic plays the sound through the EQ to see what it really did.
- **It only runs with the sound off**, so every mic is off and nothing can feed back. It starts at -42 and goes up only until the mic hears it well, never over -18 or that speaker's limit. STOP ends it, and so does the sound coming on.
- The EQ is part of the mixer, adds no delay, and sits before the limit. A recording of the main output doesn't have it. Scenes don't change it.
- Claude can read how a speaker is tuned, and start a measurement when asked.
- Not tried yet with the real speakers and mics.
- The hidden copy that watches for a crash always closes with the mixer, so an update or uninstall can't get stuck on it.

## 0.9.0
**Learn keeps the monitors, and you can see and change what it learned** (Glen, 27/12/2026).
- **Learn saves every monitor mix too**: how much of each part goes to it, and how loud that part was. A soundcheck then puts each monitor back to that, allowing for who's louder or quieter on the day. It turns a part up 6 dB over what was learned at most. A monitor with nothing learned is still built from its Auto recipe, and START says which is which.
- **On the fly corrects the mix while you play** (Glen, 27/12/2026: "slowly correct the mix as we play"). Faders and monitors start moving once it has heard 8 seconds of a part, 0.3 dB a second, and it keeps listening and correcting. A quiet verse doesn't turn anyone up. It locks once it has heard 20 seconds of everyone and nothing has needed changing for 10. If someone is always up and down it gives that 45 seconds, then locks. A monitor send you move by hand is let go. Before, each fader waited 20 seconds and the monitors came last. Step by step hasn't changed.
- **What it learned**, on Soundcheck, in place of Targets: the PA, and each monitor. Change any of it with the buttons. What was learned stays beside it, so you can go back. Nothing moves until the next soundcheck. Each scene keeps its own, and Undo works.
- Forget one, and that monitor goes back to its recipe. Build this mix, on Monitors, still builds from the recipe. Back to Auto on a phone gives what a soundcheck would.
- Claude can read what was learned and touch it up.

## 0.8.3
- The load at the top is a steady average over about 2 seconds. It used to jump to the slowest moment and fall away within a tenth of a second. Setup shows the slowest moment of the last 5 to 10 seconds with the dropouts, and Claude can read it too.

## 0.8.2
- **Gain reduction on the Mix screen** (Glen, 27/12/2026): a yellow bar comes down beside a channel's meter, with the dB above it. It shows whichever of that channel's compressors is turning down the most, up to 20 dB. It's on Main too. Only plugins that report it get a bar, like Pro-C 2, CLA-76, C4 and Renaissance Compressor.
- The installer froze while Claude Desktop was open, saying the mixer was still on. Claude Desktop keeps hidden copies of it running, and Windows couldn't close them. The installer now ends those itself, and so does uninstalling. Restart Claude Desktop afterwards so it can reach the mixer again.

## 0.8.1
**No key for updates, and the code is open** (Glen, 27/12/2026).
- The code is public on GitHub, so updates need no key and Setup no longer asks for one. It looks once, 15 seconds after it opens, or when you press Look for updates. 0.8.0 can't update to this without a key, so install this one by hand.
- It's free and open source under the AGPLv3. LICENSE and THIRD-PARTY.txt are installed with it, and Setup and the phone page say where the code is.

## 0.8.0
**Updates from inside the program** (Glen, 27/12/2026).
- It looks on GitHub 15 seconds after it opens. If there's a newer version, Setup gets a dot and an Update button. It only installs when Glen presses it, with the sound off and nothing recording. It downloads, checks the file is the one GitHub lists, asks for the usual Yes to Windows, then closes and opens again. If the answer is No, nothing changes.
- It needs a read-only GitHub key, pasted once in Setup, as the repo is private. Auto Mix Live on the same PC uses the same one. Windows keeps it scrambled for this user, and it's only ever sent to GitHub.
- Claude can't update it.
- After an update, Claude Desktop may need a restart before it can reach the mixer.

## 0.7.0
Glen's picks, 27/12/2026.
- **It opens again by itself after a crash**, with the last mix. If the sound was on it fades back in over 4 seconds, once the sound card is running. If it crashes again within ten minutes it comes back with the sound off, and after the fourth it stays closed. Opening it yourself, or with Windows, still starts with the sound off. A recording that was running is kept but doesn't carry on. It can't help if the program freezes rather than closes. `crash.txt` beside the saved mix says when and in which file it crashed.
- **Pick where recordings go**: Change folder, on Record. Ones already made stay where they were. If that drive isn't plugged in, it says so instead of recording somewhere else.
- **Record the inputs, the main output, or both.** The main output is recorded as mixed, with its fader and limit, even with the sound off, and without solo or the test tone.
- **Compressors show how far they're turning down**, in the Rack, and Claude can read it over a few seconds. Pro-C 2, CLA-76, C4 and Renaissance Compressor say so. C4's number is bigger than what really comes off.

## 0.6.1
- Claude can find the Studio 192's own mixer after Universal Control restarts. Its address had changed, and 0.6.0 only tried the old one. It looks over one connection, because PreSonus's service is slow when there are several.

## 0.6.0
- **Speakers**: On and Off at the top of the screen, sent to Home Assistant through a webhook. Home Assistant decides what gets switched. On waits for silence, and Off fades the sound out first, so the speakers don't thump. Put the webhook's address in Setup. Claude can press them too when asked.
- **Open when Windows starts**: a switch in Setup. The sound still starts off.
- **The sound card is picked up by itself** when it's switched on after the program, or goes off and comes back. The sound stays off until you turn it on. Not tried yet with the real Studio 192.

## 0.5.0
Claude can see and change the Studio 192's own mixer, the one in Universal Control (27/12/2026, Glen's choice).
- Every input's fader, mute, solo, pan, preamp gain and 48V, how much goes to each mix, the mixes, Main, what the headphones hear, and the gates, compressors, EQs and limiters. Louder fades up over up to 4 seconds. Each change is read back, so Claude says what really happened, and it can undo its own.
- Scenes, mute groups, linking and resets are left to Universal Control. dB under -9 is a close guess.
- Lock and Setup's switch stop it. Reading was tried on the real 192. So was changing a fader, sends, mute and pan. Preamps, 48V, Main and the headphones have only been tried on a made-up one so far.

## 0.4.2
- The installer connects newer versions of the Claude app too. They keep their settings in a different folder (`Claude-Data`), so 0.4.1 never showed up in Claude on the studio PC.

## 0.4.1
- The program's file is stamped with the right version. It still said 0.2.0, which would have put the wrong version in crash reports.

## 0.4.0
Claude can change everything in the mixer (26/12/2026, Glen's choice).
- **New for Claude Desktop**: turning the sound on, output limits, solo, splits, inputs and outputs, adding and removing channels and monitor mixes, the sound card, big knobs, saved chains, recordings, phones, and saving over or deleting scenes. It can look at how it's all set up first.
- Still there: levels go up 6 dB at most in 10 seconds with the sound on, no limit goes over -1, and Lock and Setup's switch stop Claude. It can't undo either of those, or see the phones' keys.
- Claude is told to turn the sound on, or delete anything, only when asked.
- Not in this one: the Studio 192's own mixer.

## 0.3.3
Waves windows came up blank, and the program crashed later (26/12/2026, found on the studio PC with Waves 9.92).
- Waves 9.92 answers a question about MIDI controls by starting itself again, and JUCE asks 2,080 times. That used up everything Windows gives a program to draw with, so the window was blank and the next plugin's window could crash the mixer. The question now goes to the part of the plugin that answers properly.
- A plugin's window is opened once, not opened, closed and opened again.
- The test of a new plugin also turns down one that uses up Windows' drawing objects. The test copy no longer leaves crash reports for Waves.

## 0.3.2
Waves plugins crashed the mixer when they were added (26/12/2026).
- WaveShell changes the order of its list while it's being opened, and JUCE then opened the wrong entry. JUCE's own fix is now in our build (`cmake/juce-fixes.cmake`). Checked with a pretend shell, not with Waves itself.
- Every plugin is opened in a separate copy of the program first, the first time it's added or tried again after the mixer opens. If it crashes there, you get a message and the mix carries on. Each try is noted in `plugin-tries.txt`, beside the saved mix.

## 0.3.1
Fixes from a read through all of it (26/12/2026).
- **Claude, with the sound on**: 6 dB in 10 seconds now holds however it's asked. Before, waiting out the clock, or turning up a channel, its group and Main together, got round it. An unmute fades in over 4 seconds. Undo and a scene switch fade up over 10 seconds anything that rises a long way. Nothing is refused, and plugins and big knobs have no limit.
- The solo output has a limit (Main's). It only had the hard stop at full scale.
- Scenes remember monitor sends by whose mix it is. After a mix was removed, a scene put levels in the wrong speaker. Saved scenes are changed over when the program opens.
- Undo after removing a channel or mix puts only that one back. It used to throw away anything added or moved since.
- Feedback is also caught when a limit is holding it under full scale: much louder than a few seconds ago and dead steady for a second and a half. A soundcheck that stops for feedback puts back every fader it turned up, not just the one that howled. Not tried on real feedback yet.
- "Check the real delay" times when the click first comes out, not its loudest point, so an echo or reverb no longer reads as delay.
- Lock holds for every screen open on the mixer, not just the one that pressed it. Phones are left alone.
- Switching a channel between mono and stereo doesn't click.
- Closing the program can't hang for minutes when something was still being asked of it.
- A plugin that keeps reporting changes no longer makes the mix save every second or two.
- Scroll wheel: under -20 dB it's 2 dB a click and half a dB with Shift, and Shift is finer on the split sliders too.
- Try again on a plugin that won't take sound in says so, where it used to crash. A damaged saved mix (an odd part letter, a chain or knob with bits missing) opens.
- Says so if the screen's way in is already in use.

## 0.3.0
- **Claude Desktop can see and change the mix**: faders, pans, mutes, sends, monitor mixes, scenes, targets, AUTO, recording, and plugins with their own settings. With the sound on, anything louder goes up 6 dB at most every 10 seconds. It can stop the sound but not start it, and can't reach output limits, the sound card, patching or phones. Everything it does shows on screen and works with Undo.
- Setup has a look only switch, and Lock stops Claude too.

## 0.2.1
- Bring to front works, from the mixer's window or a browser. Windows was refusing it after a click.
- The installer adds Microsoft's WebView2 if the PC doesn't have it. Without it the program's window was an empty box and the mixer only opened in a browser. The window now says so if it can't show the mixer.
- Tap a plugin's name on the Mix screen, or on its card in the Rack, to open the plugin's own window.
- The scroll wheel moves the fader, pan, slider or knob it's over: half a dB a click, 0.1 with Shift. Scrolling a page doesn't move faders it passes.

## 0.2.0
- **AUTO soundcheck**, on the fly or step by step, with a target for each part in each scene. Learn, Analyse with Fix and Keep. The same sums as Auto Mix Live, except instruments are measured over 0.4 s.
- **Monitor mixes build themselves** from a recipe for each person, at soundcheck or on a button.
- **Splits**: side by side or by frequency, with the quicker side held back to match.
- **Big knobs**: eight on each channel, each moving up to eight plugin settings or FX sends. A and B settings.
- **Phones**: each person changes only their own monitor. Off until turned on, with a code each.
- **Recording**: every input and the main mix to 24 bit files, and playing it back through the mixer.
Tried on a pretend Studio 192 only.

## 0.1.0
First version. VST3 plugins on every channel, monitor and the main mix; faders, pans, mutes, groups, two FX returns; a mix for each monitor; scenes with a list of what will change; delay totals and a check of the real delay; undo; limits on every output. Tried on a pretend Studio 192 only.
