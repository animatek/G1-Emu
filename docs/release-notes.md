# G1-Emu v0.1.0-alpha.34

**Editors no longer lose answers, and several G1-Emus in one project take less CPU.**

**Patch uploads from an editor.** Now and then an upload to the plugin went unanswered and the next one
failed with "Unfinished bubble" (code 6). The plugin was keeping answers that were for the editor, and
asking the synth for something at the same moment as the editor. Both are fixed (#81).

**Less CPU**
- Light patches gain the most: on a Ryzen 7 5700X, the Micro takes between 15 and 20 % less, and the
  Regular between 4 and 12 %.
- Several in one DAW: on an 8-core Windows PC, two take about 30 % less, and three about 20 to 25 % less.

**Fixes**
- A DAW no longer freezes, now and then, when it opens a project with G1-Emu in it.
- Uploading a patch from the Presets page while an editor is connected no longer spoils the upload.
- Linux and macOS: an editor opened from the plugin could keep the plugin's port after the plugin was
  closed, and then say that the synth does not answer.

Your ROM, banks and settings are kept.

## Please test

- **An editor and the plugin together:** open many patches in a row. Does one ever fail?
- **The app with an editor:** the same fix is in it, but it has had less testing than the plugin.
- **Several instances** in one project: how many can you play?

If something breaks up, stays silent or is rejected, attach the log (`%APPDATA%\Animatek\G1-Emu\g1-emu.log`
on Windows, `~/.local/share/Animatek/G1-Emu/g1-emu.log` on Linux and macOS), with your CPU and DAW.

## Known

- In CLAP, when the last instance in a project closes, new instances have no PC Port of their own
  (a JUCE limit); NME still finds them through the direct link. VST3 is not affected.
- The Micro's display shows `--` after a project reopens, though the right patch plays.
- Notes sent over the PC Port (an editor's keyboard) do not follow the pitch on the Micro: play from
  the MIDI port or the DAW.
- On a computer that cannot run the Expanded in real time it breaks up: use the Regular there.
