# G1-Emu v0.1.0-alpha.32

**Fixes, most of them found by you, and buttons for G1-Mods' randoms.** Load .pch works with big patches again, Stores are safer when
you close a project, the Micro no longer grows in memory, and a review of the whole code fixed a few
rare problems before anyone ran into them. Please use it with **Animatek NME 0.29** or later.

**Buttons for G1-Mods' randoms and variations.** With the G1-Mods OS built with the panel functions
(the web builder's step 3), the window has buttons and keys for them: **Random +** (key R) and
**Random -** (key Z) walk through the active slot's randoms, Random 0 being the patch as it was, and
**1-4** recall a variation (Ctrl + 1-4 store one). They do what Assign and the navigator keys do on a
real G1's panel. In the plugin, the variations are saved in the project and come back when it is
opened again. With Clavia's OS nothing changes.

**Load .pch on the Presets page works with big patches (#95).** A patch of more than one packet
stalled for 30 s at "Sending the patch to the synth...", with the load at 99 % and dropouts, and the
synth ended with "Error (1)". The plugin's own loader was blocking itself after the first packet.
Now it loads at once. Thanks to **Invexis (@GitHubberGeko)**, who found the cause and sent the same
fix in #96.

**"Upload rejected (code 6, Unfinished bubble)" when sending from NME (#81).** Also found by
@GitHubberGeko: when you had just changed slots, NME could send a message in the middle of an upload,
and the G1 threw it away. That one was in NME, not in G1-Emu: it is fixed in NME's next release.

**Your Stores are safer.**
- A Store made just before closing the plugin, or just before a project reloads it, could be lost:
  the plugin now writes it to the shared memory first.
- With two instances open, a Store from the one that was behind could put a different patch at that
  bank position (the one in the slot at that moment). It now writes back exactly what was stored.

**The knobs and Knob Follows Patch (#93).** With Knob Follows Patch off, a knob now moves when a MIDI
CC or the editor changes its parameter, and still stays where it was when you load another patch
into the slot, as on the hardware.

**The Micro no longer grows in memory.** G1-Emu Micro took about 120 MB more every hour it ran (its
knobs are read through a part of the chip that kept everything it was sent). It now stays flat.
From joelanders' gearmulator-md-mm, along with a fix to the DSP's code generator.

**Rare problems fixed before anyone saw them** (from a review of the whole code):
- a race between the DSP threads that could, in theory, leave the emulator waiting for ever;
- G1-Emu FX lost its input when the DAW sent a block bigger than it announced;
- at very high tempos with very large blocks (offline renders), some MIDI clock ticks were lost;
- very large audio blocks (32,768 frames) overflowed a buffer.

The sound is the same as alpha.31, bit for bit, on the Regular and the Expanded. Your ROM, banks and
settings are kept.

## Please test

- **Load .pch** with your biggest patches, in the plugin's Presets page.
- **Two instances** in one project: Store in each, close the project, open it again, and check the
  banks.
- **On a Mac with Apple Silicon:** play a project for a few minutes and send patches from NME. Any
  dropouts? Any upload rejected?

If something breaks up, stays silent or is rejected, attach the log (`%APPDATA%\Animatek\G1-Emu\g1-emu.log`
on Windows, `~/.local/share/Animatek/G1-Emu/g1-emu.log` on Linux and macOS), with your CPU and DAW.

## Known

- In CLAP, when the last instance in a project closes, new instances have no PC Port of their own
  (a JUCE limit); NME still finds them through the direct link. VST3 is not affected.
- The Micro's display shows `--` after a project reopens, though the right patch plays.
- Notes sent over the PC Port (an editor's keyboard) do not follow the pitch on the Micro: play from
  the MIDI port or the DAW.
- On a computer that cannot run the Expanded in real time it breaks up: use the Regular there.
