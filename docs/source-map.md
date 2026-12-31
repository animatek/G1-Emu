# Source map

What each file is for. Moved out of `CLAUDE.md` on 2026-12-30; a new file gets its row here.

| Path | What it is |
| --- | --- |
| `g1Lib/g1mc.*` | The CPU (68331) with its memory map: ROM, RAM, flash and the panel. |
| `g1Lib/g1flash.h` | The AMD Am29F080 flash at `$300000`. |
| `g1Lib/g1duart.h` | The PC PORT: SCN2681 DUART on a parallel bus (GP port + port E). |
| `g1Lib/g1dsp.*` | A DSP56303 with its HI08 boot ROM, attached to the CPU host port. |
| `g1Lib/g1lcd.h` | The display (HD44780). |
| `g1Lib/g1thread.*` | Precise sleeps (Windows' `sleep_for` takes 15.6 ms) and keeping the emulator's threads out of EcoQoS (#63, #65). |
| `g1Lib/g1knobs.h` | What each panel knob is assigned to (module, parameter, names, value), read from the OS's tables. |
| `cmake/Dsp56300.cmake` | DSP core fixes, applied to a build copy of upstream's DSP56300 core (`G1_DSP56300_DIR`, default `~/src/dsp56300-upstream`; the 68k core still comes from `GEARMULATOR_DIR`): the ESSI clock keeping time in busy patches and never serving the link receivers (`Dsp::writeLinkRing` fills their ring), DMA and interrupt fixes, `x:aa` cycles, and a JIT failure that returns instead of recursing (#17). `tools/overlaycheck.py` says which patches apply to a given core tree. |
| `cmake/dsp56300/pipelinestalls.h` | The DSP56300's pipeline interlocks (the manual's arithmetic, transfer and status stalls and the address register interlocks), the cycles its instruction table leaves out: G1-Emu's own file, copied beside the core's build copy, used by the JIT through `cmake/Dsp56300.cmake`. Off by default (speed); `G1_STALLS=1` turns it on. `g1stalltest` (ctest) runs the manual's examples; `dspstalls` says what a piece of code waits. See `NOTES.md`, "Pipeline stalls". |
| `cmake/Mc68k.cmake` | 68331 fixes, applied to build copies: the timer (GPT) prescaler and compares that match once (#22) in `gpt.cpp`, and the QSPI leak the Micro hit in `qsm.cpp`. |
| `app/engine.*` | `Engine`: the G1 with nothing around it (ROM in, factory OS in the flash), and its user state as a difference against the factory flash, which never carries the OS. |
| `app/hostlog.*`, `app/diaglog.*` | The shared log file; the `system:` line and the `health` line (output and link peaks, link misses) written a moment after MIDI comes in (#65). |
| `app/hostconfig.*` | What every front end shares: the per-user directory, the settings file (`HostOptions`) and the status figures (`HostStats`). |
| `app/emuhost.*` | The running G1 (flash, MIDI, audio, real time) on its own thread; used by `g1run` and `g1gui`. |
| `app/g1run.cpp`, `g1.sh` | The console front end. |
| `app/gui/`, `g1gui.sh` | `g1gui`: the window with the panel. |
| `app/gui/Settings.*` | The settings window: ROM, audio driver and device, level, raw MIDI card. |
| `app/gui/Scope.*`, `g1Lib/g1probe.h`, `g1Lib/g1cells.h` | The scope (the standalone's): the outputs and four probes on any DSP word, read once a sample by `Dsp::probe()`, picked by module output (`CellMap`: where the OS put each module's cells) and aligned to the outputs; `g1probetest` checks the map, the latencies, and that it reads what the audio gets and changes nothing. |
| `app/plugin/` | The VST3 (`g1plugin`): `Processor`, `Editor` (the same `Panel`, through `PanelHost`), and `runner.*`, which paces the engine by the host's blocks. `g1runnertest` tests the runner without a DAW. |
| `app/slotkeeper.*` | `SlotKeeper`: what each slot holds, read from the OS over the PC Port and uploaded back after a restore (#25). `g1slotkeepertest` tests it against an emulated G1. |
| `app/romfinder.*`, `g1Lib/g1rom.h` | Where the ROM comes from, and whether a file is the right one. |
| `app/audiobridge.h` | Rate conversion and the lock-free queues between the emulator and the card. |
| `app/miditransport.*` | `MidiTransport`, the interface every way of carrying the G1's MIDI bytes implements, and `makeMidiTransport()`, the one place that picks which. `EmuHost` knows none of them by name. |
| `app/alsamidi.h`, `app/alsaaudio.h`, `app/jackaudio.h` | The native Linux backend: ALSA MIDI (a `MidiTransport`), ALSA audio, JACK audio. |
| `app/juceaudio.h`, `app/jucemidi.h` | The JUCE backend: every system, and the only one off Linux. `JuceMidi` is a `MidiTransport`. |
| `app/windowsmidi.*` | The experimental Windows MIDI Services `MidiTransport`, opt-in. |
| `packaging/windows/G1-Emu.iss` | The Windows installer (Inno Setup 6), built by CI from the same files as the zip: replaces the previous version and removes hand-made copies of the plugins. |
| `tools/g1boot.cpp` | Headless boot and disassembler. |
| `tools/patchtest/` | `g1patchtest`: the test bench. |
| `tools/battery/` | `battery.py`: one patch per module type, played and measured (`docs/module-battery.md`). |
| `tools/vst3check/` | `g1vst3check`: loads the built `.vst3` through JUCE's VST3 host, two instances at once, and checks sound, state, editor, that each PC Port answers NME's greeting on its own port, the knobs as parameters and the host's program.; `--fx dir` checks G1-Emu FX's input through AudioIn. |
| `tools/reaper/` | `bench.ps1`: the installed VST3 in REAPER on Windows, end to end (a patch uploaded over the direct link, played, the project reopened and played again), with APPDATA in a work directory so the real memory is never touched. |
| `tools/dspdis.cpp` | DSP56300 disassembler (hex words on stdin). |
| `tools/dspstalls.cpp` | The same input, read as straight-line code: each instruction's cycles and the cycles it waits in the pipeline, and why. |
| `tools/jitdiff.cpp` | Runs DSP instructions on the JIT and on the interpreter (or as one block against one per block) from random states and prints what differs. |
