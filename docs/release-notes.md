# G1-Emu v0.1.0-alpha.33

**Much lighter: a fraction of the memory, and a Micro made for many instances.** Also a scope in the
app, G1-Emu FX in time with your DAW, and fixes for stuck keys and lost Stores.

**Memory.** At its peak, one G1-Emu now takes:

| Model | Before | Now |
| --- | --- | --- |
| Micro | 110 MB | 23 MB |
| Regular | 379 MB | 30 MB |
| Expanded | 736 MB | 39 MB |

Each Micro more in the same project takes about 5 MB (measured on Linux).

**The Micro is lighter on the CPU.** Its DSP runs on the plugin's own thread: eight Micros take 2.8
cores instead of 4.6 on a Ryzen 7 5700X. In return, one Micro alone has less headroom.

**G1-Emu FX is in time.** The sound that goes in now comes out exactly where the latency reported to
the DAW says. Thanks to **D-StructDNB** (#94).

**A scope, in the app** (not in the plugin). Open it from the Extras drawer: the outputs, and up to
four probes on any module of the patch that is playing. By **zombieFredrik** (#100).

**The app follows your system's audio output (Windows and macOS).** Plug in headphones and the sound
goes there; if the device you chose is not there, it plays on the default one instead of staying
silent. **If you play audio into the app:** with the system default selected it no longer opens an
input. Choose your audio interface by name in Settings. The plugins are not affected.

**Fixes**
- **A project saved right after opening it, before the G1 had started or with the audio engine off, could
  lose its patches.** If you use an earlier version, wait for the sound before saving.
- A patch could go missing from the project when the G1 was slow to answer.
- The shared banks are no longer written over when the file cannot be read.
- A Micro project opened without the Micro OS keeps its own banks.
- A key could stay down when the DAW stopped or changed its audio settings.
- MIDI could stop for good if the plugin started late.
- A Store was lost if the disk failed at that moment: it is now tried again.
- A Micro no longer starts, silent, with the rack's OS: it says what is wrong.
- Damaged project data no longer replaces an instance that is playing.

**For people who write modules (G1-Mods).** G1-Emu can now count the DSP's pipeline stalls, so a patch
runs out of time where it would on a real G1. It is off by default, because it slows some patches
down; set `G1_STALLS=1` in the environment to turn it on. Also by **zombieFredrik** (#101).

The sound is the same as before, bit for bit, on our ten reference patches. Your ROM, banks and
settings are kept.

## Please test

- **Several instances** in one project, the Micro above all: how many can you play?
- **G1-Emu FX** on a track: is it in time with the rest?
- **The app on Windows and macOS:** plug headphones in and out while it plays.

If something breaks up, stays silent or is rejected, attach the log (`%APPDATA%\Animatek\G1-Emu\g1-emu.log`
on Windows, `~/.local/share/Animatek/G1-Emu/g1-emu.log` on Linux and macOS), with your CPU and DAW.

## Known

- In CLAP, when the last instance in a project closes, new instances have no PC Port of their own
  (a JUCE limit); NME still finds them through the direct link. VST3 is not affected.
- The Micro's display shows `--` after a project reopens, though the right patch plays.
- Notes sent over the PC Port (an editor's keyboard) do not follow the pitch on the Micro: play from
  the MIDI port or the DAW.
- On a computer that cannot run the Expanded in real time it breaks up: use the Regular there.
