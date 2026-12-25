# Changes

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
