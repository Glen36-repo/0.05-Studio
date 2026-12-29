# Plugin Host changes

## 0.6.0 (unreleased)
- **Time the USB delay** (Glen, 29/12/2026), on Racks. With the sound off it plays a tenth of a second of quiet hiss down one rack's way back and times it coming back from the desk. The Delay figures then use that, not what the sound card claims. On the desk that channel's input has to be USB with its Digital Send on Pre; it can stay muted and out of Main. The separate test program did this before, and Windows Defender wouldn't let it run.

## 0.5.0 (unreleased)
- **Auto Mix Live 0.9.0 works the desk side of the racks** (Glen, 28/12/2026): its Plugins button swaps a channel for its way back in Main, and goes back to dry if this program stops. Nothing changed in here but the words: Setup's "On the desk" steps now leave each channel as it is and have the way back start out of Main, with its effect sends off.

## 0.4.0 (28/12/2026)
- **The band's tablet can work the racks** (Glen, 28/12/2026). Turn on Tablet in Setup, press Add a tablet, and type the PIN on it. It's off until you do that, and only answers on your own network.
- From the tablet: levels, mutes, big knobs, any plugin's settings, plugins on and off, A and B, dry, all dry, and Undo. It can't turn the sound on or off, add or take out plugins, or change limits and patching. Lock stops it.

## 0.3.1
- Cancel works in the small windows while the box is empty. On a channel that was off, "Level in dB" asked for a number and wouldn't close (Glen, 28/12/2026).
- Tap the light beside a plugin's name on Racks to switch it off or on. It keeps its place and its settings. The name still opens its window.
- Ctrl and click a fader sets it to 0 dB (Glen, 28/12/2026).

## 0.3.0
**A nicer look** (Glen, 28/12/2026), on every screen.
- Metal faders, metal knobs, and strips tinted in each part's colour, with the name on a plate at the bottom. Tap the name for its plugins, as before.
- Meters go from green through yellow to orange and red, with their own scale beside them and a line that hangs at the peak. Faders have more marks.
- A light on each plugin shows if it's on.
- In a short window the mutes and names stay in sight, and the plugin list scrolls.
- The program brings its own lettering (Inter and JetBrains Mono), so it looks the same on every PC.
- Updates always pick the highest version, whatever order GitHub lists them in.
- Nothing about the sound has changed.

## 0.2.0
**A health bar along the top** (Glen, 28/12/2026), on every screen.
- How much of its time the PC is using for the sound, on average, with a white line at the slowest moment since Reset. Over 100% is a dropout.
- How busy the whole PC is, and its memory, with every program counted.
- Dropouts, counted three ways, so you can tell where a click came from. **In**: sound from the card that never arrived. **Out**: sound that got back to the card too late. **Plugins**: the plugins took too long. Slow plugins usually put one on Out as well.
- Reset starts the peak and the counts again, and works when it's locked. So does turning the sound on, or changing the card.
- In and Out are worked out from when each block of sound turns up, as the sound card's driver doesn't say. Not tried yet on the real 24R.
- It takes over from Load at the top and Dropouts in Setup.
- It keeps looking for updates while it's open, every four hours. Before, it only looked once, after opening.

## 0.1.0
**The Plugin Host, for gigs** (Glen, 27/12/2026: "I want our version of SuperRack"). It's its own program, beside Studio Mix Live, with its own installer, settings and updates.
- Each vocal comes off the StudioLive 24R by USB, goes through its plugins, and goes back on its own spare channel. The desk still does all the mixing.
- It starts with Stew, Chris and Jamie from 1, 2 and 3, back on 26, 27 and 28. Change them in Setup, which also lists what to set on the desk. Two racks can't go back on the same channel.
- DRY on a rack, or ALL DRY at the bottom, sends the vocal back without its plugins. A plugin that crashes or makes bad sound is switched off, and the dry vocal carries on.
- Plugins, chains, splits, big knobs, A and B, scenes, recording the vocals and playing them back all work as they do in Studio Mix Live.
- Not in it: Claude, phones, soundcheck, tuning, and Auto Mix Live putting the dry vocals back in Main if the PC dies.
- Not tried on the real desk.
