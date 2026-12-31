# Changelog

What changes for the people who use G1-Emu, newest first. 2026, in full detail, is in
[`docs/CHANGELOG-2026.md`](docs/CHANGELOG-2026.md).

## Unreleased

## v0.1.0-alpha.34 (2026-12-31)

- On Linux and macOS, an editor opened from the plugin no longer keeps the plugin's port taken once it is closed, which left it saying that the synth does not answer.
- Now and then an editor's patch upload to the plugin went unanswered, and the next one failed with "Unfinished bubble" (code 6): the plugin no longer keeps the synth's answer to itself (#81).
- An editor's request no longer goes unanswered when it comes just as G1-Emu is asking the synth for something itself: a slot for the project, the synth settings (every 2 s in the plugin) or a knob's MIDI controllers. And an editor's messages now wait while the Presets page uploads a patch, instead of spoiling the upload.
- A DAW no longer freezes, now and then, when it opens a project with G1-Emu in it.
- Several G1-Emus in one DAW take less CPU: on an 8-core Windows PC, two take about 30 % less and three about 20 to 25 % less.
- G1-Emu takes less CPU, most of all with light patches: on a Ryzen 7 5700X, the Micro between 15 and 20 % less and the Regular between 4 and 12 %.
