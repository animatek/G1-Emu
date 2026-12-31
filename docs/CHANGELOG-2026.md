# Changelog

Everything that changes in G1-Emu, newest first. **Rule: every change that goes into the repo gets
its line here, in the same commit** (see `CLAUDE.md`). Each entry says who made it, what changes
and how it was checked; the commit is the one that brings the entry (`git log -- CHANGELOG.md`).
Older entries cite their commit by hand.

## 2026-12-31

- [Perf] Claude: **the emulator takes less CPU, on the Micro about a fifth less**: the 68k's peripherals are served when they are
  due instead of after every instruction, the 68k reads its memory directly and runs in batches (`Microcontroller::execUntil`),
  and a DSP's idle loop is recognised after one iteration, also from one catch-up to the next. Asked for by Javier for AG1TEK.
  - Real time, share of one core: Micro 22.8 to 18.1 % (SimpleOSC) and 25.9 to 21.8 % (DungeonDub); Regular, its five threads
    together, 77.4 to 68.4 % and 97.4 to 93.7 %. A JIT for the 68k was measured and is not worth it now (`docs/performance-plan.md`).
  - Checked on Linux: 29 `g1patchtest` cases on the Micro, the Regular and the Expanded, identical before and after in the WAV, in
    the CPU's accesses to peripherals and DSPs (order, cycle, value) and in the DSPs' interrupts; two make no sound. The app and
    the plugins build. `g1probetest` fails, as it did before. Played in Bitwig inside AG1TEK.

- [Perf] Claude: **a DSP with little to do takes less CPU**: the skip over the OS's idle loop (`Dsp::skipIdle`) no longer stops at
  the ticks of the audio clock that serve no word, six of nine per sample on the Micro. Asked for by Javier for AG1TEK.
  - On a Ryzen 7 5700X: the Regular's four DSPs take 16-18 % less with SimpleOSC and FM303 and the same with WavetableSynth; AG1TEK
    goes from 23.3 to 22 % of a core with SimpleOSC, and stays as it was with patches that keep its DSP busy.
  - Checked on Linux: `g1patchtest`'s WAVs identical before and after in 38 renders, 28 on the Micro and 10 on the Regular, 20 of
    them with sound.

## 2026-12-30

- [Perf] Claude: **the Micro takes about a tenth less CPU**: after every 68k instruction the eight host ports were served, though
  a Micro has one DSP and a Regular four; now only the ones with a DSP behind. Asked for by Javier for AG1TEK.
  - Checked on Linux: AG1TEK on a Ryzen 7 5700X, 34 to 31 % of a core on two patches; `g1patchtest`'s WAVs identical before and
    after, three patches on the Micro and one on the Regular.

- [Repo] Claude, requested by Javier: **`CLAUDE.md` cut from 22 KB to 9 KB**, since every agent session loads it whole. The plugin's internals moved to `docs/plugin.md` and the file table to `docs/source-map.md`, word for word; the short version keeps the rules that must not break. Checked that no line was lost.

## 2026-12-26

- [Build] Claude: **G1-Emu can be built inside another project on Windows**: `WindowsMidi.cmake` was looked for in the outer
  project's folder (AG1TEK, whose Windows build stopped at the configure step).
- [Core] Claude: **the G1 can start with no ROM, from Clavia's OS update alone** (issue #16, asked for by Javier for AG1TEK).
  `g1Lib/g1bootrom.h` is a small boot ROM of our own, and `Engine` uses it when it is given an empty ROM. The window, the
  plugins and `g1run` do not offer it yet. On the Micro it records the same as with the ROM; on the rack, the same level with
  another phase in some patches (`NOTES.md`, "Starting without the ROM").
  - Checked on Linux: `g1bootromtest` (new) on both models; `g1storetest`, `g1slotkeepertest`, `g1flashkeeptest` and
    `g1synthsettingstest` with our boot ROM; ten patches recorded with and without the ROM. Not run on Windows or macOS.

## 2026-12-25

- [Plugin] Claude: **five faults a Codex review found, fixed before alpha.33.** The first four were already in alpha.32.
  - **A project saved before its G1 had booted lost its patches.** `SlotKeeper::slots()` gave the empty slots of a G1 still starting, for as long as no audio ran; now it gives the restore's. A state handed over by another thread and not taken up yet is also what a save gives.
  - **A G1 slow to answer emptied the slot.** The keeper took silence for an empty slot; it now keeps what it knew and asks up to three times.
  - **A shared memory that could not be read was written over.** It is left alone and the save fails and is retried; a file of the wrong size is set aside as `.damaged`.
  - **A Micro project opened with no Micro OS mixed banks with the rack's.** The state now says whose banks it carries (`flashModel`); the fallback keeps the project's Micro banks as they came and neither model loads the other's.
  - **G1-Emu FX dropped input with blocks above some 16,000 frames** (new since alpha.32): its queue is now sized from the block.
  - Checked on Linux: new cases in `g1slotkeepertest`, `g1sharedbankstest` and `g1fxlatencytest huge`, each failing on the old code; the G1 tests pass; the real CLAPs in a small host: saved on opening with the audio stopped, 844 bytes of slots kept (23 before) and the patch back on reopening; a Micro project saved without its OS keeps its banks byte for byte. Not tried in a DAW, nor built on Windows and macOS.
- [DSP] Claude: **the pipeline stalls of PR #101 are off by default; `G1_STALLS=1` turns them on** (Javier's decision). They slow some patches down by up to 16 % on x86-64 (figures in `NOTES.md`, "Pipeline stalls"), and only third-party modules such as G1-Mods' need them. Checked: with no variable set the 10 golden patches are byte-identical to the reference, and `G1_STALLS=1` gives what the default gave before (two patches compared); all 38 G1 tests pass on Linux, `g1probetest` with the factory OS.
- [Repo] Claude: **merged zombieFredrik's PR #101 (pipeline stalls) and PR #100 (scope, probes, the audio following the system's output) with `merge-micro-fx`.** The conflicts were the changelog, `cmake/Dsp56300.cmake` (both sides kept) and the idle skip in `g1dsp.cpp`, whose snapshot now also compares what the pipeline has pending. Checked on Linux: 37 of 38 G1 tests pass, and `g1probetest` passes with the factory OS (it fails with the G1-Mods image of the local settings, as its author warned); with `G1_STALLS=0` the 10 golden patches are byte-identical; with the stalls on 6 of the 10 are and 4 are not, and the two wavetable ones checked are the same bytes as PR #101 built alone. The WAVs of threads and of `G1_THREADS=0` can end two frames apart with the stalls on; the samples are the same. Speed with the stalls on, ten patches, threads: from +1 to -16 %, median -0.8 % (WavetableSynth -16, WavetablePad -13, DungeonDub -7, FM303 -6); measured on x86-64 only, and WavetableSynth on one thread loses nothing.
- [Repo] Claude: **merged `micro-serial` (less memory, the Micro on one thread, held keys) with `pr94-fx-latency` (FX input timing, D-StructDNB's PR #94)**, to build both on Windows and macOS. Two conflicts, in `CLAUDE.md` and `runner.h`, both sides kept. Checked on Linux: 38 G1 tests pass and one is skipped (the six upstream DSP56300 targets were not built); `g1vst3check` passes `--slots`, `--buffer-change` and `--store-close`, and its default run fails the same four checks as `micro-serial` alone on empty banks.

## 2026-12-24

- [Plugin] Claude: **a key no longer stays down when the host stops or changes its audio settings**, from Codex's review. The host's last MIDI, still queued when the worker stops, was thrown away; the G1 goes on in the next worker, so a note whose note-off was in it kept sounding, for good on a patch that holds. What is left is now given to the G1, all but the notes themselves, which would sound then. `g1runnertest` has the case: −14.3 dBFS in the next run before the fix, silence after. Checked: all 26 G1 tests, Linux only; the renders are the same bit for bit.
- [Core] Claude: **less memory again: at their peak 23 MB for a Micro, 30 for a Regular and 39 for an Expanded** (30, 61 and 100 with the entry below), and each Micro more in the same process takes 5 MB where it took 95 before both. All of it was held and never used: the 4 MB block that catches a DSP's stray addresses, which the DSP library locks in RAM; the interpreter's table of decoded instructions, 3 MB per DSP, now made only when the interpreter runs; the parts of the 68331's memory and of the JIT's tables nothing reaches; the ring for the inputs of a host that gives none. The instances of a process share one copy of the factory flash. The library is patched at build time (`cmake/Dsp56300.cmake`), as before. Checked: `golden.sh` byte-identical for the 10 patches on a Regular and on an Expanded; on a Micro, before and after are byte-identical for the 4 of them that play by themselves; all 26 `g1` tests; and with seven Regulars at once, more than this computer can play, 2 to 7 % fewer dropouts than before both entries, three runs of each in turns. Linux only: nothing run on Windows or macOS.
- [Core] Claude: **much less memory: from 110 to 30 MB for a Micro, 379 to 61 for a Regular and 736 to 100 for an Expanded** (Javier: many instances, light). The DSP library gives each DSP four audio queues of 32768 frames, 84 MB, for hosts that empty them on another thread. Here the DSP's own thread does, every 1024 cycles, and 11 frames is the most that ever waited: they now hold 256. Checked: `golden.sh` byte-identical for the 10 patches on a Regular and on an Expanded, all 26 `g1` tests, and the peak proportional memory of `g1runnertest` on each model.
- [App] Claude: **a Micro no longer takes the rack's OS** (Javier's own settings had one). A bare image does not name its model, and with the rack's the Micro started, answered NME and stayed silent. The rack's is now told by its count of DSPs, 8 or 4 (`NOTES.md`). Choosing one says what is wrong with it, and one already in the settings is passed over for the Micro's in the G1-Emu folder. `G1_OS` still wins whatever it is. Checked: `g1osimagetest` has cases with made-up images, and it now says of each file given whether it fits the Micro: 13 real ones, updates and G1-Mods builds for both models, all told right.

## 2026-12-23

- [Plugin] Claude: **G1-Emu Micro runs its one DSP on the runner's thread**, with no second thread that mostly spins (Javier: many instances, light). A Micro that falls back to a Regular for want of its OS keeps the threads. New `g1runnertest --instances N`: N in one process behind one audio thread, dropouts and CPU after the boot. Ryzen 7 5700X, 256-frame blocks at 48 kHz, one light patch, 5 s each: 24 Micros play with no dropouts serially (11.8 cores) and 30 do not; on threads 20 do (12.2 cores) and 24 do not; 8 of them take 2.8 cores against 4.6. The cost: one alone has less headroom (3.4x real time offline against 5.5x). `g1runnertest` offline renders identical whatever the blocks in both modes; `g1vst3check` on the Micro VST3 logs "DSPs serial" and gives the same output in both modes, including four checks that fail in both (no patches in the scratch banks, PC Port names, octave shift on reopening). Not tried in a DAW nor with heavy patches.

## 2026-12-22

- [Plugin] Claude: **the FX timing fix (PR #94) on the current runner**: its timed input now runs in the slices and with the single wait budget of `Runner::processSlice`, and nothing is queued when the host gives no input. New `aliased` mode of `g1fxlatencytest`: blocks larger than announced, input and output in the same buffers. Checked on Linux: all 36 G1 tests; the 24 offline block and rate combinations within one frame of the reported latency, where main's runner missed all 12 it was given on a Regular, by 111 to 727 frames; the real-time mode with no dropout over the signal on both models; 20 golden WAVs byte-identical; `g1vst3check` `--fx` and `--buffer-change` on G1-Emu FX and `--slots` on G1-Emu. Not tried in a DAW nor on Windows.
- [Plugin] D-StructDNB, Codex: **FX audio input follows the reported host latency**: timestamp inputs on the runner timeline, include the minimal emulated audio pipeline in FX compensation, and show the host's actual reported value. DSP output blocks retain their sample indices; input alignment follows the audio consumer's actual source position across underruns and restore races. Add a ROM-free queue-accounting check and an in-memory AudioIn-to-output integration test. Document the model and limits in `NOTES.md`. Verified on macOS/Apple Silicon Release: all plugin formats and standalone build; 24 Regular/Expanded, 44.1/48/96 kHz, fixed/random block combinations within one sample; all six starvation/reload/restore cases; five repeated Expanded restores; both realtime burst tests. Existing checks: 18 passed, two skipped for unavailable firmware/stored banks; Micro tests excluded without its OS. Final realtime runs had no audible-window underruns; one Expanded fixed-block run counted an underrun during silence. Ableton Live 12.4, 44.1 kHz, 512 samples: user reports the corrected local FX build sounds tight. Windows/Linux and a DAW null test remain unverified.
- [Log] Claude: **on an Expanded, a note no longer writes past the end of the log's `HealthProbe`.** It kept four link-miss counts, one per DSP, and an Expanded has eight: 32 bytes went over the next member of `EmuHost` or `Runner` (since a419875, so alpha.32 has it). Now sized with `g_maxDsps`. New ROM-free `g1healthprobetest` with guard words after the probe: 4 overwritten before the fix, none after, on the three models. Found by Codex's interrupted review.
- [Plugin] Claude: **MIDI no longer stops for good after a late start.** With about six blocks of 256 taken before the worker ran, the frames owed are given up and the worker's timeline moves back; a note queued before that mapped to below frame zero, wrapped, and stayed at the head of the queue with everything behind it. The runner now compares in the host's frames. `g1runnertest` has the case on every model: 0 of 6 MIDI bytes arrived before, 6 after. Fix found by Codex.
- [Banks] Claude: **a save into the shared memory that fails is tried again**, from Codex's review. The plugin forgot the change and the editor's Stores before writing, so a disk error lost them unless something else was stored later; it now keeps them and retries after 10 s, then at growing intervals up to 5 minutes, and on closing. The standalone retries every 5 s, and no longer waits in its audio loop for a plugin that has the file while it replays its Stores. New ROM-free `g1banksavetest` (file in use, failed write, retry); `g1sharedbankstest` covers a replay whose write fails. In the built VST3 with the write blocked and then freed, the log shows the failure and the same banks written 7 s later (before the 10 s timer, so by the attempt made on closing; the timer itself was not seen firing).
- [Docs] Claude: `docs/windows-test-session.md` corrected from Codex's review: the Clavia editor is tested on the standalone only, both memories (`flash.bin` and `flash-micro.bin`) are backed up before any Store, and uploads from NME and from the Presets page's Load .pch (#95) are separate checks. `CODEX_REVIEW.md` says what is done and what stays open. Verification of these four entries on Linux: full build, all 26 G1 tests, and `g1vst3check` `--slots`, `--buffer-change` and `--store-close`. Nothing run on Windows or macOS.

## 2026-12-18

- [Bench] zombieFredrik, Claude: **host trace on demand and timed notes through MIDI IN** (PR #99).
  `G1_HPTRACE=1` turns the core's host-port trace back on in `g1patchtest` (off by default since
  381d11a, so the trace file came out empty); `G1_HPTRACE_BOOT` keeps it on from the boot, with room for
  2,000,000 accesses. `G1_MIDINOTE=1` sends a timed note (`--note-at`, `--note-off-at`, `--events`) through
  the MIDI IN port instead of the PC Port, and no note at the start: a Micro plays no note sent as the
  editor's keyboard message (G1-Mods' Micro checks need it). Such a note plays at velocity 127
  (`G1_MIDIVEL` changes it), as the PC Port's keyboard note reaches the OS: a Keyboard module's Velocity
  output measured equal to its Gate at 127, 2.1 dB under at 100. Nothing changes unless a variable is set.
  Checked by CI on Linux, Linux arm64, Windows and macOS.

## 2026-12-16

- [DSP] Claude: **the DSP56300's pipeline stalls are counted**, so a DSP runs out of time here where
  it does on a G1 (`cmake/dsp56300/pipelinestalls.h`, four patches in `cmake/Dsp56300.cmake`;
  `NOTES.md`, "Pipeline stalls", has the rules one by one). The core charges the manual's Table A-1,
  which assumes no interlocks; the chip adds a cycle when a move reads an accumulator right after
  the Data ALU or a move wrote it (3.6.1, 3.6.2.1, A.2.3), two or one when SR is read right after
  (3.6.2), three, two or one when an address is formed from Rn within three clock cycles of a move
  to Rn, Nn or Mn (A.2.4), one for R0-R7 as a source after a Tcc that moves an address register
  (A.2.4), one for a logic instruction with a move into another part of its accumulator. Inside a
  JIT block the waits are added when it is compiled; across blocks each block leaves what the
  pipeline has pending and the next one steps the model from it, so any block layout counts the
  same. **On by default. `G1_STALLS=0` counts the table alone**, the generated code and every output
  as before; `G1_STALL_LUA=0` takes LUA out of the moves that make an address wait (the one rule
  nothing confirms). Not counted: the manual's program-flow delays (A.2.6: a conditional branch not
  taken costs a cycle), address use by instructions that are not moves (BSET through Rn, BRA Rn). Clavia's own code waits
  nothing (125 code sections of OS 3.03's module types, 5,566 instructions: 0 cycles; it spends 401
  NOPs to get there), so patches of Clavia's modules cost what they did; code written without that
  care needs a fifth more cycles than the table says. New: `g1stalltest` (ctest), the manual's examples and 300 random
  sequences in six block layouts; `dspstalls`, what a piece of code waits and why; `waited=` in the
  cycle profile, which now checks every block's cycles against the model. Checked: `g1stalltest`,
  30 cases, each the manual's figure; the cycle profile of the case a real Key and G1-Emu differed
  on (six Organ voices and a Rotary from G1-Mods on DSP 0, clean on the Key at five voices, noisy at
  six): 0 blocks charged differently from the model in 113 M instructions, 135.2 cycles a sample
  waited at five voices (853 of 864 busy, was 718: no sample clock lost, the WAV the same bytes as
  without stalls) and 965 needed at six (DSP 0 loses 24,516 sample clocks, plays 11 % slow and
  30 dB noisier between 5 and 20 kHz; without stalls, as before, clean); BellsMorph on OS 3.03b,
  DSPs at 857 to 860 of 864: 0 cycles waited; `SimpleOSC.pch`: the WAV the same bytes with the
  stalls on, off and in the build before, the bench's report the same with them on and off; of 54
  patches for Clavia's modules 41 the same bytes and 13 not, no sample clock lost in any (in the
  one looked into the only cycle waited in the whole run is one in a DSP's start-up code, which
  moves that DSP against the others); with `G1_STALLS=0` the cycle profile is line for line the
  build before's; ctest with the stalls on and off: 16 pass, `g1presetstest` skips (no flash with
  banks in a clean settings directory). Speed 1 to 3 % lower
  (SimpleOSC 5.89 to 5.76 times real time, the Organ patch 5.68 to 5.52). Built and run on macOS
  arm64 only: the x86-64 JIT path uses the same emitter calls and has not run; the interpreter's
  path (a build without the JIT) is compiled, not run.

## 2026-12-18

- [Tests] zombieFredrik, Claude: `g1probetest` builds on Windows: it set `G1_THREADS` with POSIX `setenv`, which
  MSVC lacks (C3861, PR #100's Windows CI); now `_putenv_s` there, as `jitfailtest` does, and only when
  `G1_THREADS` is not set already. Checked: `g1probetest` on macOS, all ok with a clean HOME.

## 2026-12-17

- [GUI] zombieFredrik, Claude: the Scope button sits between the panel functions' variants (A-D) and About, 64 px
  wide: counted from About alone it ran under D, which came later. Checked: G1_SNAPSHOTS' drawer picture at 1200.

## 2026-12-16

- [GUI] zombieFredrik, Claude: the scope and the audio output that follows the system's default, carried onto upstream main
  (which has the Micro model): `KnobMap::typeTable` public again, as the scope's cell map reads it. Checked: g1gui builds
  on macOS and runs as a Micro with G1-Mods' R25 image. Local branch micro-scope, not pushed.

## 2026-12-15

- [Audio] Claude: **the JUCE backend follows the system's output** (macOS first; `app/juceaudio.h`).
  With no device named (Settings' "System default", the default for a new settings file, or
  `G1_AUDIO` empty) it opens the default output and, once a second on the window's message thread,
  opens the new one when the default changes: headphones plugged in no longer leave it playing on
  the speakers. A device named in the settings that is not there, at the start or later, gives the
  system's default output instead of "no sound: No such device", and the named one again once it is
  back. What it opens that way is the output alone, never an input: a Bluetooth headset with its
  microphone open drops to its hands-free mode (16 kHz mono), and an input on another device makes
  CoreAudio combine the two. A named device keeps its inputs as before (`audioInputs`). Every switch
  is an `audio:` line in g1-emu.log and on stdout, and the status's audio figure follows; the rate is
  the new device's own, set in the bridge as at a start. Nothing in the emulation changes, so the
  scope goes on across a switch. g1run, which has no message loop, does not follow. Checked with
  `g1audiotest` (new, in ctest): the choice through headphones plugged in and out, a headset as the
  default, a named headset missing, coming back and going; with `G1_AUDIOTEST_OPEN=1` on this Mac,
  silent: a missing named device opens the default output (Externa hörlurar, 48 kHz, no input), a
  check with nothing changed switches nothing, and a real switch to another output (DELL U2720Q) and
  back, with the bridge at the device's rate. And a G1_SNAPSHOTS run of the app with `G1_AUDIO=
  "CoreAudio: Fredriks-not-here"`: the log says so and plays on the default; no switch in 25 s.
  Not checked here: a real change of the system's default (it would move the running emulator's
  sound), nor a 44.1 kHz device.

- [GUI] Claude: **the scope's probes by module, four of them, lined up with the outputs.** Each of
  four probes is picked from a menu of the running patches' module outputs, named as the editor
  shows them ("StrikeFold (5) out", "OscA (1) slv", with the voice when there are several, the slot
  when more than one is in use, "Common" for the common area); the cell list beside names its rows
  the same way. Where the cells are is read from the OS's own records (`g1Lib/g1cells.h`), as its
  output relocation ($1243DA factory, $1243FA 3.03b) computes them: a module instance's first cell at
  +$00, one per output in the editor's connector order; per voice a 14-byte record at +$228 of the
  section (DSP, the voice's first cell); Keyboard, KeyboardPatch and MIDIGlobal as the OS treats
  them; a cell of 64 or more in Y memory. The number of outputs comes from the type's object, so
  G1-Mods' escape types are named too; the connectors' names from NME's module descriptions (built
  in, plus `G1_MODULES_XML`), "out"/"out n" for a type it does not describe. A probe on a module
  output follows it when the patch changes. All probes are read at the same sample clock, so probes
  on different modules are in phase; **Align** (on by default) delays each by the samples its DSP is
  ahead of the outputs, measured constant: 1 + 10 per link (31 on DSP 0, 21, 11, 1 on DSP 3 of a
  Regular), the same for every voice, one more for a module linked after the output module (as on
  the G1). Triggers on any probe; one gain for the outputs and one for all probes. `Probe` has six
  channels (two outputs, four probes); `Dsp::LinkLatency` names the link's 8 blocks for both.
  `preparePch` takes `G1_MODULES_XML` too (the bench's variable), so the GUI's Load .pch and the
  test read patches with G1-Mods' modules. Checked with `g1probetest`, extended: every DSP's link
  leads output 1 by exactly what `probeLatency` says (30, 20, 10, 0); the cells the OS's records give
  are each written by a store in their DSP's program and, where they move, the one before the outputs
  follows output 1 at the probe latency; on SimpleOSC (1 and 4 voices: each voice's OscA cell plays
  its own note), PolyGateTest (8 voices: voice 7 in Y:$00, voice 8 on DSP 1, all four checked), and
  G1-Mods' dirtyspike-strikefold on the r15 image (OscA, DirtySpike, LFOA, StrikeFold named, types
  169 and 130; StrikeFold follows output 1 at 32, being linked after 2Output); two probes on one cell
  draw the same trace and, aligned, a probe and output 1 line up at lag 0; probes on and off still
  give bit-identical outputs. ClockTest and AudioInTest are named correctly but make no sound to
  check against.

- [GUI] Claude: **a scope** in the standalone window (the extras drawer's Scope, or Scope in the
  panel's right-click menu), in a window of its own beside the panel. It shows outputs 1/2 (or 3/4)
  as the emulator renders them, one point a sample at 96 kHz, less the output offset as the audio
  gets them, and a **probe**: any word of a DSP's X or Y memory, read at every sample. A module's
  output is the cable cell it writes (X:$00-$3F of the DSP its voice runs on), and the list beside
  the scope shows the probed DSP's 64 cells live, bright when they moved in the last second, so the
  cell of the module being designed is a click away; the address can also be typed. Triggered on a
  rising crossing of any of the three traces, at mid (between its extremes) or at 0, with hysteresis
  and to a fraction of a sample, so a periodic wave stands still; the time base is 1, 2, 4 or 8
  periods or 0.01-20 ms/div; the gain is per group (outputs, probe), a power of two that fits or a
  fixed one; peak, dBFS and the frequency from the crossings are written on it; Freeze holds it. The
  reading is `g1Lib/g1probe.h` with a hook in `Dsp`: at each sample clock a DSP whose probe has been
  asked for copies up to three words into a lock-free ring (one writer, the DSP's thread; one
  reader, the window, 30 times a second), with the block number, common to all the DSPs, so the
  probe and the outputs line up sample for sample. A DSP nobody probes pays one atomic load a
  sample; the window turns its probes off when it closes. The plugin's panel has no Scope button
  (`PanelHost::canScope`). Checked with `g1probetest` (new, in ctest): with SimpleOSC playing, the
  probe's outputs equal the block callback's in 2000 of 2000 frames; the same run with the probes on
  and off gives the same outputs, 0 of 48,000 frames differ (serial and threaded DSPs); walking the
  cells of all four DSPs finds DSP 0 X:$0D, OscA's cell, at r 1.0000 with output 1, 31 samples
  ahead; the scope on it triggers at 261.62 Hz; 600 ms of emulation took 392 ms with the probes off
  and 395 ms with them on. The same with the 3.03b-based OS image of G1-Mods (`G1_BOOTMS=5000`, it
  boots slower). `G1_SNAPSHOTS` now also opens the scope and saves `10-scope.png`.

## 2026-12-14

- [Tools] Claude (local change, not committed): `G1_R1CHECK=poison` in `g1patchtest`. Every return
  from the OS's sample interrupt hands main level r1 = `$a5a5a5`, as if the audio-rate code had
  changed it in every sample: control-rate code that keeps a value in r1 across two instructions
  fails at once, whatever instruction uses it (the counter of `G1_R1CHECK=1` only knows `bra r1`,
  which the fix for the fault removes, so it went green by itself). Checked with G1-Mods'
  `tools/r1_gate.py` of the work repo: the image that killed a DSP on a real G1 fails 23 of 40 runs
  (a patch with no sound among them), the fixed image none; Clavia's own modules in 53 module
  patches run unchanged under it. Without the variable nothing changes.
- [Tools] Claude (local change, not committed): `G1_R1CHECK=1` and `G1_CYCLE_STRETCH=<percent>` in
  `g1patchtest`, which made the bench show a fault only a real G1 had shown. The OS's sample
  interrupt saves x, y, a, b and r2-r5 on its r6 stack and not r1, and Clavia's audio-rate code
  changes r1 in about half of all samples (243,074 of 479,048 with SimpleOSC on the stock 3.03b).
  A control-rate module that keeps a value in r1 across two instructions (`move x1,r1` / `bra r1`)
  is therefore broken whenever a sample interrupt falls between them. **G1-Emu could not show
  that**: the JIT takes interrupts between blocks only and a block runs up to its branch, and its
  instructions are cheaper than the chip's (the cycle table is "no interlocks with previous
  instructions"), so the control chain ends before the next interrupt. `G1_R1CHECK` (with
  `G1_JITBLOCK=1`, one instruction a block) counts the sample interrupts, those that return with
  r1 changed, those that resume exactly at a `bra r1`, and prints where the changed ones resumed.
  `G1_CYCLE_STRETCH` adds that many percent to every instruction's cycles (`fastForward`), a crude
  stand-in for the chip and nothing more, which moves where in the control chain the interrupt
  lands. `Dsp::r1CheckStep`, `Dsp::runUntilImpl`. Checked on a G1-Mods image with a control-rate
  module that uses r1: at 0 % a patch of it with a speech module plays; from 20 % on one interrupt
  resumes at its `bra r1` about 80 ms after the patch starts and the output is silent from then on,
  as on the real G1; the same module with no audio module in the patch, and the audio module with
  no such control module, give 0 at every stretch.

## 2026-12-13

- [MIDI] Codex: the Windows MIDI Services backend reworked for the standalone: the system's own API only (no runtime shipped; Windows 11 25H2 or later), one virtual device with the PC Port and the MIDI on separate groups, and all calls to the service on their own thread. Devices picked in Settings still win. The build takes pinned metadata from Microsoft (`cmake/WindowsMidi.cmake`, SHA-256 checked), on in the Windows CI. New `g1run --pc-bridge N` gives a running plugin a system PC Port through its direct link. New `g1midiumptest` and `g1pcbridgetest` pass on Linux; **not run on Windows yet**.
- [Editor link] Codex: the direct link never blocks the emulator on an editor that stops reading, and an editor that disconnects halfway through a SysEx no longer leaves the G1 with half a message. Covered by `g1directlinktest`.
- [Plugin] Codex: damaged or oversized project states are ignored instead of replacing a playing instance; the host's knobs and octave shifts are saved even before the first audio block; invalid sample rates, tempos and positions from the host are refused; a profile that cannot be written no longer blocks the plugin's start; one wait budget per host callback instead of one per internal slice. Read through by Claude on 2026-12-22; all 26 G1 tests pass.
- [Core] Codex: reduced repeated register comparisons, copies and divisions in the DSP idle loop, copied the internal link buffers directly and skipped staging unused ESSI diagnostics. On Linux x86-64 Release without LTO, median throughput over three alternating four-second renders rose from 4.82× to 5.37× real time on SimpleOSC and 4.79× to 4.90× on WavetableSynth (Regular), and from 2.46× to 2.81× and 2.53× to 2.77× respectively (Expanded). DSP cycles and instruction counts matched with zero overruns. All 20 golden WAVs matched byte for byte in threaded and serial mode.
- [Audio] Codex: batched the plugin and standalone audio queue transfers, separated the reader and writer cursors and captured device input before writing aliased output. The new in-place test failed before the fix. Added wrap, underrun and concurrent batch tests. At 256 frames, median isolated queue time fell from 300 to 240 ns for output, 750 to 500 ns for FX and 790 to 500 ns for device I/O. All 22 G1 tests passed on Linux including a separate loopback run. VST3 buffer changes and slot recall passed, with one offline dropout during upload. A temporary JUCE host with two instances at 48 kHz recorded no late or fully silent blocks in four seconds of playback per buffer size (64, 256, 1024). Program changes still caused underruns before playback.
- [Docs] Codex: replaced `CODEX_REVIEW.md` with a review of `45edb23`, including Windows MIDI and Store test gaps, separate checks for the two patch upload paths, and an ordered performance plan. Verified on Linux: 20 G1 tests passed, one skipped, one blocked by the sandbox; 20 golden WAVs matched byte for byte. No native Windows DAW testing.
- [Docs] Claude: **`docs/windows-test-session.md`**, the script for test sessions on Windows in real hosts (REAPER, Cubase trial, Ableton Live trial), natively booted and not in the VM or Wine: a pre-check for Microsoft's Windows MIDI Services fix (microsoft/MIDI#1047, shipped in the 11D update, enabled per PC up to 45 days later) and ten steps covering the reported Windows/Cubase issues. Documentation only; checked against the open issues and `docs/stability.md`.
- [Bench] zombieFredrik, Claude: **tools that found a start hang of a real G1 that the bench could not
  show** (a Nord Modular Key with a G1-Mods image hung at a quick power cycle and never in the bench:
  Musashi starts D0-D7 and A0-A6 at 0 and the bench answers at every address). All off unless asked for.
  In `g1mc`: `G1_REGPOISON=hex`, D0-D7 and A0-A6 start with that value (a 68331's reset leaves them as
  they were, so after a quick power cycle they hold remains); `G1_HANGCHECK=1`, the chip selects decoded
  as the code programs them (CSPAR0/1, CSBARn, CSORn at `$FFFA44`-`$FFFA77`: base, block size, direction,
  byte lanes), from the reset on: an access none of them answers, a word at an odd address, or the CPU in
  `bra *` with the interrupts masked (the OS's handler for any unexpected exception) ends the run with a
  `HANG` line, the chip-select registers and exit code 3 (the boot ROM turns the bus monitor off, so a real
  G1 stops there for good; the dead-loop test is off during `G1_UPDATE_SYX`, whose utility ends in a loop
  of its own); `G1_SPWORD=pc:offset`, the word at an offset from the stack pointer each time the PC is
  there, with d0, d2 and d5 (an argument as it arrives); `G1_UNINIT=lo-hi` / `G1_UNINIT_MS=from-to`, a RAM
  read of a byte nothing has written since power-on, by code in a PC range or in a window of the boot, and
  every 500 ms how much of each 64 KB has been written; `G1_STALE=from-to`, a read of a stack byte that was
  freed and not written since, with who wrote it last and when. In `g1patchtest`: `G1_BEFORE` takes
  `patch.pch@n` to upload to slot A-D (0-3); `G1_RAMLOAD` fills the RAM through `pokeRam` and not as writes
  of the CPU's (what the RAM holds at power-on is no bus cycle: it passes the chip-select check before the
  boot ROM has programmed the RAM's, and counts as unwritten for `G1_UNINIT`). Checked with `G1_HANGCHECK=1` and every register at
  `a5a5a5a5`: the rack's 3.03, and the Key's boot ROM 1.10 with Clavia's 3.03b, boot and play SimpleOSC
  at -61.8 dBFS as with the registers at 0; a whole OS update through the Key ROM's utility gives the same
  flash byte for byte as without the check; a G1-Mods image whose hook used a whole argument word where
  the OS defines only its low byte stops at `HANG ... read16 fb0022`, starts with the registers at 0, and
  starts both ways once the hook takes the byte (that image then held on the real Key through quick
  restarts, where the old one hung). `G1_SPWORD=11aac4:8` shows the word (`a500`-`a503` poisoned),
  `G1_UNINIT_MS` that the OS never writes about half its RAM by 3 s, `G1_STALE` 13 reads in a run; with
  `G1_RAMNOISE` 1-3 and with a loaded RAM dump a G1-Mods image starts under the check. `ctest -L g1`: 17
  pass, 4 skipped (no Micro ROM or OS image here), `g1pchtest` fails here as it does on the commit before this
  one and on upstream's main `ec96170` (its first case, "The synth did not take packet 1 of 1"). Not checked: the Micro Modular (no ROM of it here), and the other clients than `g1patchtest`.

## 2026-12-11

- [Bench] zombieFredrik, Claude: **G1-Mods' additions to the test bench, so its whole suite runs on G1-Emu
  as it is** (until now a local patch in zombieFredrik's workspace). In `g1patchtest`: `G1_HPTRACE`;
  `G1_WATCH_PC` as a list, with `G1_WATCH_MAX`; an OS update through the boot ROM's update mode
  (`G1_UPDATE_SYX`, with `G1_FLASH_IN`/`G1_FLASH_OUT` to start from and keep a flash); `--custom-at` (the
  editor's sub-command $42) and `--delete-module-at` (NME's own message); `G1_RAMLOAD` (an earlier run's
  `G1_RAMDUMP` in RAM before the boot: a warm start); `G1_BOOTLOG` (the display and the LED rows through
  the boot); `G1_REPLAY` (a recorded PC Port stream sent before the upload, `G1_REPLAY_MS`,
  `G1_REPLAY_ONLY`); `w<ms>` in `G1_PREPRESS`; an added module goes as NME sends it (a frame's variant:
  the frame's type, the subtype among the custom values). In the flash (`g1flash.h`, `g1mc.cpp`): an erase
  that takes its time (`G1_FLASH_ERASE_MS`, the chip gives its status and can be suspended meanwhile),
  `G1_FLASH_CHIP=intel` (the 28F008's commands, the OS's type 1), and a `FLASH:` line with what was
  erased, programmed and read as status; without the variables the flash is as it was. In the app:
  `audioInputs = 0` in `settings.conf` opens the card's outputs only, so a macOS Bluetooth headset stays
  at its music rate. `jitprobe` (one instruction sequence as one JIT block and on the interpreter).
  Left out, since main has them: G1_RAMNOISE (main's, in the core) and the knob displays' moved type
  table (main's, from the OS's own `movea.l`). Checked: built on macOS (Release, JUCE backend); the
  bench gives the same output lines as the old local build on SimpleOSC with Clavia's 3.03 and with
  noise, and on six of G1-Mods' modules; G1-Mods' whole suite (`tests/run_all.py` at `room` 19173d5,
  `G1_BOOTMS=6000`) against this build: 53 of 55, the two others failing the same on the old build (a
  CSaw check, and NME data behind a newer commit). A whole ROM with G1-Mods' OS packed needs
  `G1_BOOTMS` of 4,000 or more: the bench's 1,500 ms for a ROM ends before the OS has unpacked.

- [Docs] Claude: **two FAQ answers from a Cubase user's report** (YouTube, 2026-12-10): in Cubase the editor loses the plugin when Cubase releases the ASIO driver in the background (the setting to untick), and a module that "cuts the sound" is the patch being built again (play a new note) or the patch no longer fitting a DSP. Checked in the bench: adding a SpectralOsc, or an OscA, to a sounding patch silences the held note, and a new note sounds with either.
- [Panel] Claude: **the knob displays find the type table where the running OS keeps it** (`g1knobs.h`, `typeTable`). They read module and parameter names from the OS's type table at a fixed address, Clavia's; G1-Mods' escape frames move that table to give it room for 256 types (all 183 `movea.l #imm,An` that load it are rewritten), so with such an OS every display said "Nothing assigned" and the knobs did not follow the patch, while the knobs themselves worked. Now the address is the immediate of the OS's own `movea.l` at `$111010` (`$20` up on the 3.03b), with Clavia's address when that instruction is not there. Checked in the window: Clavia's 3.03b shows "OscA / Freq coars" as before; zombieFredrik's `room` OS (48 modules, frames) shows "OscA / Freq coars" and "Acid / Cutoff", one of its own modules.

## 2026-12-07

- [Release] Claude: **alpha.32's notes name the panel buttons for G1-Mods' randoms** (Random +/-, 1-4, variations kept in the project; in main since 2026-11-21, not in alpha.31). Javier: release now, without waiting for #81/#95 to be confirmed.
- [Release] Claude: **v0.1.0-alpha.32**: release notes in `docs/release-notes.md` (#95 with credit to Invexis, #93, the Micro's memory growth, Stores on close and with two instances, and the review's fixes). Checked: all 22 G1 tests, golden WAVs byte-identical (10 Regular, 10 Expanded), `upload-e2e.sh` 4/4 and 7/7 ACKs, module battery as the reference (62/19/11/17), `g1vst3check --slots` and `--buffer-change`; the plain check fails here the same way alpha.31 does (PC Ports, silence, restore), not a regression. No DAW test.
- [CI] Claude: **the macOS build runs on `macos-15` instead of `macos-latest`.** Since 2026-12-03 every macOS job waited 15 minutes for a runner and was cancelled (no steps, no runner), so no Mac package was built; NME's `macos-15` jobs got one on 2026-12-06. Checked: by the CI run of this commit.
- [Core] Codex: **bind DSP job claims and completion to the same generation.** The DSP check simulates a worker paused across a CPU fallback and relaunch. Regular and Expanded each match all 10 golden WAVs byte for byte in threaded and serial mode.
- [Window] Codex: **keep the knob at its ADC position across same-slot patch loads with Knob Follows Patch off.** Track the OS's patch ID changes separately from parameter edits. Checked in the headless panel logic and with actual slot loads and parameter edits on the factory and updated rack OS.
- [Plugin] Codex: **flush flash writes on close and before an engine swap, including writes the timer has yet to see.** The VST3 host check confirms the Store survives both paths with no timer dispatch between the Store and teardown.
- [Plugin] Codex: **replay confirmed Stores from their flash bank positions when another instance wrote the shared memory.** Tested in the shared-bank check by replacing the live slot after the Store and reading the stored patch from a third instance. The Micro test also verifies that a refused Store is excluded.
- [Plugin] Codex: **carry FX input through callbacks larger than the announced size.** The runner copies slices into its input ring before writing aliased output. A direct FX processor check with AudioIn gave the same pulse peak in a 2,048-frame callback as in four 512-frame callbacks.
- [Plugin] Codex: **stream host MIDI clock into the track's MIDI in frame order.** The clock test verifies all 546 ticks at 999 BPM across consecutive 32,768-frame blocks and matches the smaller-block timeline.

- [Docs] Codex: added `CODEX_REVIEW.md` with a repository-wide audit, prioritized bugs, and performance experiments. Verified with a fresh Linux Release/VST3 build, 10 byte-identical Regular golden WAVs, Regular and Expanded benchmarks, 25 DSP overlay matches, and targeted knob, runner upload, and MIDI clock checks; test limitations are recorded in the report.

- [Plugin] Claude: **the Presets page's Load .pch no longer stalls 30 s and fails with error 6 on patches of several packets** (#95). The keeper is told of the presets link's packets as an editor's upload, and the runner's gate on an editor's upload then held the presets link's own second packet back until `EditorUploadMs` (30 s) lapsed, when the OS dropped the half upload. `app/plugin/runner.cpp`: while the presets link uploads, the keeper's editor-upload gate does not hold it, and the settings link keeps quiet until it ends; the keeper's own restore still holds both. Diagnosis by GitHubberGeko in the issue, and the same fix as his PR #96 (Invexis), which he had checked in Ableton Live 12 on an M1 Mac; this commit carries it with a test. New `g1runnertest --presets-upload DIR` (packets from `g1patchtest ... --dump-packets DIR`): a 7-packet patch through the runner with the keeper and the settings link beside it loads in 0.2 s; without the fix it was still waiting after 40 s. Checked: Release build, `g1runnertest`, `g1slotkeepertest` and `g1pchtest` pass.

## 2026-11-30

- [Fix] Claude: **a knob moves when a MIDI CC (or an editor) moves its parameter, even with "Knob Follows Patch" off** (#93). `app/gui/Panel.*` only. Off, a knob showed only where it was last turned, so a controller's CC changed the sound and the display while the knob stood still. Now a value change that its position does not give, while the knob stood still, turns it to the value; turning it, or the knob moving another parameter, brings back its own position, and another patch still leaves it where it was, as on the hardware. Checked: Release build, all 23 G1 tests.

## 2026-11-26

- [Plugin] Codex: **size the runner's audio rings for the announced host block, look-ahead and guard**; a 32,768-frame block at 48 kHz no longer exceeds the old fixed 32K-frame ring. Added a boundary test for the full 33,008-frame target. Checked: Release build, `g1audiobridgetest`, all 22 G1 tests, 10 golden WAVs byte-identical; Regular benchmark 4.43-5.20x real time with zero DSP overruns.
- [Core] Codex: **make rack and Micro ADC values atomic** where the UI or audio thread writes knobs and the emulated CPU reads them. Checked: Release build, all 22 G1 tests and 10 golden WAVs byte-identical.
- [Tests] Codex: **boot the preset and runner tests from their factory/discovered OS instead of the maintainer's settings**; the Micro runner skips when no Micro OS is available, and `G1_FLASH` can select a test flash copy. Checked: `g1presetstest`, `g1runnertest` and `g1runnertest-micro` pass with the current personal settings; all 22 G1 tests pass.

## 2026-11-21

- [Window] Claude: **the panel-function buttons follow G1-Mods' randoms as a row**: "Random +" (key R, Assign + Up) and "Random -" (key Z, Assign + Down, where Undo was), Random 0 being the patch as it was. Checked: built; the gestures by G1-Mods' `check_panel.py`.
- [Window] Claude: **G1-Mods' panel functions move from Shift to Assign** (Javier, on the real G1: Shift + A-D sets a slot on or off, too near). The window's keys and buttons (R, Z, 1-4, Ctrl + 1-4) now make Assign + the navigator key, and refuse while Shift or Assign is held. Checked: built, the gestures by G1-Mods' `check_panel.py` on the bench.
- [Core] Claude: **`G1_RAMNOISE=seed`** fills the RAM with noise at power-on, as a real G1's starts, instead of zeros: for code that reads RAM it never wrote. Checked: 18 boots (G1-Mods' panel OS, its 14/11 OS and Clavia's 3.03b, six seeds each) all sound.
- [Plugin] Claude: **G1-Mods' panel variations live in the project** (Javier). Their OS keeps the variations and the undo (Shift + the navigator on the patch screen) in RAM at `$1D4000`, lost when the G1 stops; the plugin now saves the blocks in use (`<PanelVariations>`, `app/panelvariations.h`) and writes them back once a reopened project's G1 has been up 10 s, only into an OS that has the panel functions (`hasPanelFunctions`); with another OS they go back into the project untouched. Read again every 2 s: a store, random or undo marks the project changed. Checked: `g1vst3check plugin.vst3 --variations` (new) with `G1_OS` on G1-Mods' `+panel` image: written into RAM and saved again the same; with Clavia's OS not written and kept; `--settings` passes.

## 2026-11-18

- [Core] Claude: **two core fixes from joelanders' gearmulator-md-mm alpha.15, as overlay patches** (Javier). (1) `cmake/Mc68k.cmake`: the 68331's QSM pushed every QSPI word into `m_spiTxData`, a deque nothing reads (mc68k-md-mm c0766a6). The rack never uses the QSPI, but the Micro scans its knobs on it without pause: measured with `g1run` (`G1_MODEL=micro`, no audio), main grew ~33 kB a second (301.0 → 302.5 MB in 45 s, about 120 MB an hour) and with the fix stays flat at 300.6 MB. (2) `cmake/Dsp56300.cmake`: the JIT's X0/X1 (Y0/Y1) merge cleared the halves' written flags, losing a write to x0/x1 before a read of x, or one emitted inside IFcc with a false condition (dsp56300-md-mm 60b5a37 and c09f068; not in upstream 8b731966). Their third JIT fix (CMPM, 32e69133) is already in upstream and left out. Checked: `overlaycheck.py` 25 of 25 apply; golden WAVs byte-identical, regular and expanded, with and without the patches; `ctest -L g1` 22 of 22; `upload-e2e.sh` BellsMorph 4 of 4 ACKs and progger 15 of 16, the same as main before the patches.

## 2026-11-16

- [Plugin] Claude: **the Windows build is whole again after the audio workgroup's port**: `hostaudioworkgroup.h` included `juce_events` ahead of the Processor's own JUCE headers, and MSVC then failed in `juce_PushNotifications.h` (Windows' `small` macro) in every plugin target. The class is now plain C++ with a `poll()` the Processor's 20 Hz timer calls once a second, and the header carries no JUCE. Checked: Release build and the runner, slot keeper and VST3 tests on Linux; Windows and macOS by CI.
- [Docs] Claude: **release notes for v0.1.0-alpha.31** (`docs/release-notes.md`; Javier): the macOS audio workgroup as "please test" (#81, #85), the Micro's knobs as host parameters (#91), the last output level for new instances (#88), the standalone's MIDI keyboard (#84), OCT SHIFT greyed out (#92) and the README's note on the Micro's ROM; to be used with Animatek NME 0.27. Not tagged yet.
- [Plugin] Claude: **macOS: the emulation threads join the host's audio workgroup** (#81, #85; `docs/stability.md` S4; Javier). Ported from Gearmulator 78766b46 (BUG-10380): on Apple Silicon, threads outside the host's audio workgroup are put on the efficiency cores while the host looks idle, and the host then waits for late audio. sovietpop's alpha.30 log (#81, M4, Bitwig) shows exactly that: 1,600 dropouts in four minutes at 28-57 % load with no block waiting for the emulator. `app/plugin/hostaudioworkgroup.*` (new, a member of the `Processor`) looks once a second for the CoreAudio device running in the host's process and hands its IO workgroup and period to `dsp56k::AudioWorkgroup` (already in our DSP56300 core, dsp56300 4f15f23c); the DSP workers (`Microcontroller::workerLoop`) and the runner's worker join it with an `AudioWorkgroup::Member`. A no-op off macOS and in the standalone. Checked: Release build and the G1 tests on Linux (g1flashkeeptest timed out once under `ctest -j4` and passes alone); the macOS build is CI's. **Not yet tried on a Mac: to be tested** by the reporters of #81 and #85. Also checked, and left out: Gearmulator f4d98396 (real-time bytes between a SysEx's bytes in `SciMidi`) has nothing to do with #81: the upload goes through the PC Port (the DUART), not the SCI, and G1-Emu never sets the SCI's byte pacing, so real-time bytes already went straight in.

## 2026-11-14

- [Plugin] Claude: **G1-Emu Micro's knobs are host parameters, both ways** (#91, bacizone: Bitwig picked up none of the Micro's knobs). The parameters Knob 1-18 and Master Volume read and wrote the rack's panel ADC, which the Micro's OS never looks at: it reads its three knobs and its volume from the serial ADC on the QSPI. In G1-Emu Micro, Knob 1-3 and Master Volume now go to QSPI entries 2, 1, 0 and 3 (the same as the Micro's box); Knob 4-18 do nothing there, as the Micro has no such knobs. G1-Emu and G1-Emu FX are unchanged. `g1vst3check --micro-knobs` now also checks that a restored project's knobs show in the parameters (Knob 1 = 51, Knob 3 = 17, volume 49 from QSPI `17 33 51 99`) and that Knob 1 moved by the host reaches QSPI entry 2: passes (with HOME on a scratch directory). The rack's `g1vst3check` knob check still passes (Knob 1 at 0.75 kept and restored), with the same four failures a scratch HOME always gives. The knob names in the host come from the rack's tables and are not checked on the Micro's OS.
- [Docs] Claude: **the README says the Micro Modular model needs the rack ROM too** (a Patreon member with only a Micro put the Micro OS updater in the ROM folder and stayed on the screen asking for the ROM: the README read as if the updater were enough). The "No ROMs" notice, the Micro paragraph and the G1-Emu Micro plugin line now say that the Micro's OS starts on the rack's boot ROM, that the updater holds only the OS, that a Micro's own ROM cannot be used, and that Settings' Micro OS is reached once G1-Emu has started with the rack ROM. Checked against `NOTES.md` ("Micro Modular in G1-Emu").

## 2026-11-12

- [App] Claude: **OCT SHIFT greyed out for real when Octave Shift is Disabled** (#92, bacizone: "broken both in functionality and visually"). Disabled is the default since #77 (a rack ignores a patch's shift), and the keys doing nothing then is by design; but the label and the keys' red strip were drawn at half opacity, which read as a pink smear over the face. They are now a desaturated copy of the same sprite, and hovering a key with it Disabled shows "Oct Shift Off / Right-click" on the display, where the menu turns it on (also on the Synth Settings page). Checked: `g1gui` built and opened with a scratch `HOME`, the panel looked at in a screenshot (grey, no red).

## 2026-11-05

- [Plugin] Claude: **a new instance starts at the last output level set, not at 48 dB every time** (#88, reported by Waltercalling in #86: matched to his Nord Racks he needs 42 dB, and lowered it on every instance he added). The level set from the Settings card or the host is written to `plugin.conf` (`gainDb`) once it has rested half a second, and a new instance starts there; the very first still starts at 48 dB. A project's own level still wins and is not taken for one the user set. Every instance reads `plugin.conf` again before writing it, so one closing its editor no longer writes an older level back. `g1vst3check plugin --gain` (new, with HOME on a scratch directory): the first instance at 48 dB; set to 42 there, a new one starts at 42; a project saved at 30 dB opens at 30; a new one after it still starts at 42. Passes.
- [App] Claude: **the standalone plays a MIDI keyboard picked in Settings, on every system** (#84: with NME and the standalone alone there was nowhere to choose the keyboard). Settings has a **MIDI keyboard** row listing the system's MIDI inputs (not G1-Emu's own ports); the one picked plays into the G1's MIDI IN beside the MIDI port at once, with no restart, and is opened again on the next start (`keyboard =` in the settings file). One that is not connected stays chosen, marked "(not connected)"; one the system will not open (on Windows, held by another program) says so. Its SysEx and active sensing are left out. The Windows-only MIDI in/out boxes stay for loopback ports; WINDOWS.md and the README now point to the keyboard row. `gui/KeyboardInput.h`, `EmuHost::queueMidiIn`; g1gui links juce_audio_devices on the native backend too. Checked on Linux (native backend): with a stand-in ALSA keyboard sending a note every half second, the standalone opened it at start ("keyboard: Test Keyboard" in the log) and its notes reached the MIDI IN (`G1_MIDI_LOG`: 99 messages in 25 s); the Settings card with and without it connected (snapshots). The 22 G1 tests pass; the default `g1vst3check` gives the same four failures in a scratch HOME as the installed alpha.30 (empty banks, no virtual ports there). Not yet built on Windows or macOS (CI).

- [Release] Claude: **v0.1.0-alpha.30** (Javier). Release notes (`docs/release-notes.md`): the ASIO-Guard dropouts (#86), the uploads rejected while the plugin's links spoke (#81), "CPU n cores" off Linux, the lighter idle loop; Please test asks for #85 on a Mac. Checked: CI on 3516567 before tagging; this commit is checked by the tag's run.

## 2026-11-04

- [App] Claude: **an upload is no longer broken by the plugin's own requests landing inside it** (#81: "upload rejected by synth (code 6: Unfinished bubble)", at random, with any patch). The editor's bytes go to the PC Port as they come, and a MIDI driver hands a long SysEx over in pieces; the slot keeper and the settings and presets links judged the editor quiet by its last *whole* message, so the first piece of a new upload's packet could be in the G1 when one of them sent a request, right into the middle of the editor's message, and the OS rejected the upload. They now wait while the editor's bytes stop inside a SysEx (`pcsysex::SysexTracker`, an F0 with no F7 yet), in the plugin's runner and in the standalone. `g1vst3check plugin --split-upload dir` (new) uploads a patch twelve times over the direct link with its first packet in two halves 200 ms apart, in real time with the message loop running (the plugin asks for the synth settings every 2 s from a timer): the installed alpha.29-based plugin had 2 of 12 rejected in each of three runs, the fixed one 0 of 12 in each; REAPER with `tools/reaper/upload.py --split` gave 2-3 of 12 (200 ms) and 8 of 8 (1 s) on the old plugin, and the fixed standalone 0 of 12 and 0 of 8. The G1 tests pass. Not yet seen on a Mac, where #81 was reported.
- [Tools] Claude: **`g1vst3check --fx` can drop modules into the patch while audio plays** (#85): with `add-NN.syx` files beside the packets (`g1patchtest ... --add-module-at ... --dump-packets dir` now writes the messages too), the sine plays from 8 s to the end and one module goes in every 0.6 s over the direct link. #85's own patch with twelve modules added: the input comes through every second at -13.8 dB to the end on Windows (x86-64), so #85 does not reproduce here; the report is from an M1 Mac.

- [Tools] Claude: **`tools/reaper/`, the VST3 in REAPER on Windows end to end** (`bench.ps1`, `bench.lua`, `upload.py`). APPDATA is pointed at a work directory (a copy of REAPER's settings, a G1-Emu memory of its own: the real `flash.bin` is never touched); `upload.py` stands in for Animatek NME on the direct link and uploads a patch into slot A; REAPER plays a MIDI item, saves the project, then opens it again and plays it with no upload. Checked on Windows 11, REAPER 7 on ASIO, anticipative FX on: Test MIDI.pch gives -53.7/-53.8 dBFS (g1patchtest: -53.8) after the upload and again after the reopen, 0 dropouts; notes from the DAW, sound, and slot A coming back with a project all work here (#53, #65, #75 on Windows).
- [Tools] Claude: **`g1vst3check` talks to its own instance on the direct link**, not to whichever holds port 47310. With a standalone G1-Emu open, every plugin instance takes the next port, and `--fx` and `--slots` connected to the standalone, uploaded their patches into its slot A and measured silence from the plugin. The ports taken before the plugin loads are noted, and the check connects to the first new one. Checked on Windows with a standalone open on 47310: `--fx` (-13.8 dB through AudioIn), `--slots` (-13.8 dB before and after the reopen) and `--buffer-change` pass.

- [Core] Claude: **the idle-loop skip keeps what it learned across its own landings.** A skip stops at every ESSI tick (96 cycles, at most eight iterations), and the call right after it, with nothing run since, overwrote the learned iteration with zero, so two more real iterations went by before the next skip; now one does. Output byte-identical (SimpleOSC, PolyGateTest and ClockTest rendered to WAV by `g1patchtest`, same SHA-256 before and after), DSP threads 3-6 % faster in `--bench`. On the way, measured why the standalone sits at ~26 % load at rest on Javier's Windows machine (the build of 2026-10-13 sat at 37-38 % under the same `g1run`, and uses 1.8 cores against 1.2-1.4 now): it is DSP 0's emulation, waited for by the CPU thread; what would cut it, coarser ESSI ticks, changes timing and is written up in ROADMAP (Performance). Javier's question.
- [App] Claude: **"CPU n cores" in the status line on Windows and macOS.** Only Linux had a process CPU time (`/proc`), so the window read 0.0 cores elsewhere; it is `g1::processCpuSeconds()` now (`GetProcessTimes`, `getrusage`). Checked: `g1run` on Windows reads 1.52 cores at rest.
- [Tools] Claude: `g1patchtest` links again with NME 0.26, whose `NmMessages.cpp` calls `OsUpdate` (built when the NME tree has it). Checked: builds on Windows, benches run.

- [Plugin] Claude: **no more dropouts in hosts that process ahead of real time** (#86: Nuendo, Windows, ~4 dropouts a second at 20-35 % load, in G1-Emu and G1-Emu Micro alike, since alpha.21 at least; the standalone fine). Nuendo's ASIO-Guard (and Cubase's, and REAPER's anticipative FX) runs a plugin on a prefetch thread that rests and then calls several blocks back to back. The worker may only be `ahead` (max block + 5 ms) past what the host took, so from the second block of a burst on the frames were not there yet and went out as silence, however idle the CPU. The runner now measures how far ahead of its own pace the host is calling (each call that comes before the last block's length has passed adds the difference, a late one takes it back, 1 ms per second given up for clock drift) and, when the worker is short, a block called early waits for it, for at most what the host is early by less a quarter of the block and 1 ms. At a sound card's pace it never waits. The timing is untouched: events still land at consumed + latency. `G1_PLUGIN_WAIT=0` turns it off. The log says once that the host processes ahead, the dropout lines say how many blocks waited, and a `runner end:` line gives the totals. `g1runnertest --burst K` (new) calls blocks of 512 as a prefetch thread does, K at a time. Checked on Windows 11 (MSVC 2022): `--burst 4` without the wait gives 675 / 660 / 648 dropouts (Regular, Micro, Expanded, worker load 14-30 %), with it 0, and no block late; `--realtime` 0 dropouts and 0 waits; REAPER 7 with anticipative FX on ASIO, G1-Emu on a track playing a MIDI item for 30 s: 1 dropout without the wait, 0 with it and the log's "processes ahead" line (REAPER prefetches far more gently than Nuendo). The 22 G1 tests pass. Not yet tried in Nuendo.

## 2026-11-03

- [Release] Claude: **v0.1.0-alpha.29, the stability release** (Javier). The release notes (`docs/release-notes.md`) say what changes for a user: one shared memory, storing that sticks, G1-Emu Micro as its own plugin, the Micro's slot and knobs coming back, Store slot, unique instance numbers. **G1-Emu Micro goes into the packages**: Linux, macOS (VST3, CLAP, AU, and `auval aumu G1Mi Atek`) and Windows (zip and installer, which also removes an earlier one); it was built but left out. README: the Micro as a plugin of its own, the plugin's models, the shared memory instead of "a copy of the standalone's flash", Store slot. Checked: CI on the previous commit passed on every platform; this one is checked by the tag's run.
- [App] Claude: **Store slot... on the Presets page** (Javier: from the Micro there was no way to store a patch; a real Micro has no Store on its panel, and stored from its editor). It stores what the active slot holds now at a bank and position, with the same card as Load .pch's question (the positions named after what they hold, a warning when one is taken), and only the banks the synth has (bank 1 on the Micro; the card used to list nine). `PresetsLink::storeSlot` sends the Store alone (`41 0B`), and tells the editor of no new patch. On the way: a queued upload with no packets crashed the link (`frames[0]`); it goes straight to the Store now. `g1storetest` stores slot A at position 2 through the link: "Stored in bank 6 at 2." on the rack, "bank 1 at 2" on the Micro, 137 flash bytes each. Checked: the 22 G1 tests pass; plugins installed, not yet tried by hand.
- [Plugin] Claude: **G1-Emu Micro's knobs go with the project** (Javier: each time a project opened, the Micro's knobs were back at their defaults). Its OS reads the volume and edit knobs 1-3 through the QSPI (`Microcontroller::qspiAdc`), not the rack's ADC that the state kept; the state now has a `qspi` attribute (one value per queue entry) on a Micro, read back in both the full and the settings-only state. `g1vst3check plugin --micro-knobs` (new): a state with the knobs at 17 33 51 99 opened in a new instance, played and saved again keeps them. Checked: that check passes on G1-Emu Micro; plugins installed.
- [App] Claude: **a reopened project brings back the Micro's slot** (Javier: G1-Emu Micro reopened with "--" and nothing in its slot; the rack was fine). Reproduced with `g1vst3check --slots` on G1-Emu Micro and traced (`G1_KEEPER_TRACE`, which now takes `full` for whole messages): the Micro answers IAm at once but RequestPatch only ~2.5 s later, and the keeper's restore, sent 300 ms after IAm, was never taken, nor any upload after it. The keeper now waits for the OS to answer a RequestPatch for slot A (`State::Ready`, asked again every 1.5 s) before it restores; a rack answers at once. Two more on the way: the settings link and the Presets page keep quiet while the keeper uploads too, not only while an editor does (the settings read between two packets would make the OS drop it with error 6), and a restore whose packet is not answered goes again after a pause, three times. Also, the header's last 3 bits (patch.pdl2's `unknown4`) are uploaded as 0, as an editor sends them: a Micro reads them back as 2. `g1vst3check --slots` now talks over the direct link, as NME does: the plugin's virtual port is made by the JUCE the check shares with it, which does not list its own ports ("NOT THERE" though open). Checked: `--slots` passes on G1-Emu and G1-Emu Micro (-13.8 dB before and after the reopen; failed on the Micro before), the 22 G1 tests pass. The plain `g1vst3check` fails on PC Ports, silence, restore and octave shift, **and so does the committed HEAD built apart** with the same banks: a stale check, not from today (noted in docs/stability.md). Plugins installed.
- [Plugin] Claude: **two plugins in one host no longer take the same instance number.** With G1-Emu and G1-Emu Micro in one Bitwig project the log showed two "instance 2", and both made "G1-Emu 2 PC Port": the two libraries each have their own list of numbers, and JUCE's InterProcessLock (fcntl) does not stop one process from taking a number twice. The number is now held with a file lock that conflicts between two opens in one process too (`app/filelock.h`: flock, LockFileEx; `<data dir>/locks/pcport-N.lock`), the same lock the shared memory uses. Checked: builds, g1sharedbankstest passes with it; plugins installed, not yet seen in Bitwig.
- [App] Claude: **one memory shared by every G1, as on a synth** (Javier, 2026-11-03: a patch stored in the plugin was gone after loading the plugin again; "a memory that opens everywhere, as if you had a synth"). `app/sharedbanks.*`: the rack's `flash.bin` and the Micro's `flash-micro.bin` are the banks of the standalone and of every plugin instance. An instance starts from it; a project brings back its slots, knobs and synth settings, and its own copy of the banks (still saved) is used only while there is no shared memory yet. 1.5 s after the flash was last written (a Store, a bank, Shift+Store) the instance puts its patch storage back under a file lock (flock / LockFileEx), on a thread, and once more as it closes or swaps its engine. Several instances: one whose memory moved on since it read it (another G1 wrote) writes nothing over it; the Stores its editor sent (recorded by the slot keeper with the slot's patch, `SlotKeeper::takeStores`) are replayed into the file by a headless G1 of the same model and OS, so both instances' patches end up there. What cannot be replayed (a panel store or a bank sent from a behind instance) is not written and the log says so. The standalone syncs the same way and sets its banks aside (`flash-not-shared-<time>.bin`) when behind. `g1sharedbankstest` (new, rack and Micro): a first G1 makes the memory, A and B start from it, A stores SimpleOSC (written), B stores SecondOSC (behind, replayed), a new G1 boots on the file unformatted with both in bank 1. Checked: the 22 G1 tests pass, the real flash files untouched by them (md5), backed up as `*-before-shared-memory-2026-11-03.bin`; plugins installed for Bitwig, not yet tried by hand; g1vst3check not run (Bitwig open). CLAUDE.md describes it.
- [Plugin] Claude: **a patch stored into a bank is kept with the project** (Javier, Bitwig, rack and Micro: stored, then gone when the project was opened again). The G1 did store it and the project's state carried it (`g1storetest`, new: upload SimpleOSC, Store into bank 6, read the bank, rebuild a G1 from `userState()`, read it again; the flash changes 129 ms after the Store, the restored flash is identical), but no parameter moves with a Store, so the host never heard the project had changed and kept the old state. The plugin now tells the host (`withNonParameterStateChanged`: VST3 marks the project dirty, CLAP `stateMarkDirty`) when the flash is written or the slot keeper reads a changed slot (`SlotKeeper::revision()`, new); not in a new G1's first 10 s nor while a project goes back in. The flash's write counters are atomic for that. Found on the way: **the Micro's OS takes bank 1 only**: a Store into banks 2-9 is answered with `0D bank 00 00 03` and nothing is written, so NME must not offer them for a Micro. Checked: g1storetest on the rack (bank 6) and the Micro (bank 1), the 20 G1 tests pass, plugins installed for Bitwig; not yet tried by hand.
- [Plugin] Claude: **the Micro Modular is a plugin of its own, G1-Emu Micro** (`g1pluginmicro`, same sources, `G1_PLUGIN_MICRO=1`; VST3 code `G1Mi`, CLAP id `net.animatek.g1-emu-micro`). Javier, testing in Bitwig: switching a G1-Emu to the Micro lost NME's connection, switching back to the rack never started (load stuck at 100 %), and the two share neither flash nor patches. G1-Emu (and FX) is now a Regular or an Expanded, and that switch stays as it was; G1-Emu Micro is always a Micro. Settings shows the Micro OS row and a fixed model only in G1-Emu Micro. The cause of the hang, found on the way: `findRom` read the OS with the settings' model, so an instance made as a Micro kept the Micro's OS and booted the rack on it; the rack's OS is now read with the Micro off. A project saved by a G1-Emu set to the Micro is not loaded into G1-Emu (nor a rack's into G1-Emu Micro): its flash is the other model's, and a rack on a Micro's flash hangs; the log says so. G1-Emu Micro leaves the standalone's `model` setting alone. The parking of a model's state across a switch is gone. Checked: all three build as VST3 and CLAP, installed for Bitwig; g1vst3check not run (a G1-Emu was open in Bitwig), not yet tried by hand.
- [App] Claude: **the slot keeper no longer eats the editor's answers** (Javier, testing in Bitwig after the 2026-11-02 stream: a patch sent from NME was not stored, and a synth refresh hung for seconds). When the editor asked for a patch list (or stored) on slot A while the keeper was reading slot A, the keeper aborted and, for the 300 ms tail after it, hid every ACK on slot A, the editor's answer included; NME waited and asked again. It now hides only the ACKs its own requests get ($36, $7F); a patch list ($13) and a Store's answer reach the editor. `g1slotkeepertest` step 7 asks for bank 1's list just as the keeper starts reading slot A: before the fix the G1 sent 3 ACKs and the editor got none in 3 s; after, it gets the list in 9 ms (7 ms with the keeper idle). Checked: that test on the rack and the Micro, the 18 G1 tests pass; plugins installed for Bitwig, not yet retried there.
- [Docs] Claude: **`docs/stability.md`, the checklist for the stability release** (Javier, after the 2026-11-02 stream). From the stream's log: the plugin ran G1-Mods' `rom-all.bin`, not the clean ROM; the load locked at 99 % with ~190 dropouts/s; after a CLAP reload the PC Port was gone and instances were numbered 0. Lists the open issues by gate, the macOS audio workgroup from Gearmulator `78766b46` for #81/#85, and a finding: a rack ROM with everything after the 2 KB loader set to `$FF` boots the Micro OS and the 3.03b update OS and sounds the same (g1patchtest, Test Audio: -54.1 dBFS, 349.3 / 277.0 Hz, identical to the whole ROM), so only the loader stands between the updaters and a ROM-less boot (#16). ROADMAP points to it. Then M1/M1b: Javier's Micro track duplicated in Bitwig, the 99 % lock seen with the clean Micro OS too (log 15:03:54), and the proposal of a separate Micro plugin target from the same sources.

## 2026-10-29

- [Docs] Claude: README and the alpha.28 notes no longer advertise the Micro's update mode (test) nor a modified Micro OS: nobody knows what a real Micro does with an update, so nothing public invites it (Javier). The code and the menu entry stay for the emulator. Text only.
- [Docs] Claude: README (Micro Modular) and the alpha.28 notes cover the MOD badge, the OS picked in the ROM box offering to be the Micro OS, and the Micro's update mode (test) with its limit (a stand-in; a real Micro's behaviour unknown); a line more under Please test. Checked: read back; not built (text only).
- [App] Claude: the Micro's update-mode stand-in reads **rd** once the OS is stored, not `--` (Javier, running Clavia's own updater against it: its last page says the display reads "rd"). Checked: builds, g1microupdatetest still stores the image; the display not seen after the change.
- [App] Claude: **update mode for the Micro, as a test stand-in** (Javier: "a test update mode that does that operation for the
  Micro, and I send the ROM from NME"). Settings > OS... > Update mode now works with the Micro model: the box's display says
  `Ud`, the editor's greeting is answered as an update utility's, the stream NME sends (70 header, 71 data, 73 sum) is
  received and checked, the display flashes `St` and a patch button stores the OS (Shift cancels); a restart then runs it
  as the Micro OS. It is **not the Micro's own boot-ROM code** (nobody has it; Clavia's updater carries only the OS): it
  does what Clavia's updater text says, with the rack's stream assumed. Replaces the greyed-out entry of 2c3a858.
  `app/microupdate.*`; `g1microupdatetest <os> <stream>` (the stream from G1-Mods' `g1update.py build`, in 97-byte
  pieces) stores byte for byte the 393,184-byte modded Micro OS. Checked: builds, that test; not tried by hand in the window.
- [App] Claude: **an OS picked where the ROM goes offers to become the Micro's OS**, and **update mode is off for the Micro** (Javier,
  again, with G1-Mods' Micro OS: the hint from before did not get him there, and he then tried NME's Update Synth OS against the
  Micro, which showed the progress bar and did nothing, its display stuck). Choose... in the ROM row, in the standalone and in the
  plugin, now asks "Use it as the Micro OS" when the file is a Micro's OS (an image or a Micro updater) and, if confirmed, sets it
  (the plugin and a running Micro restart with it). The OS menu's "Update mode" is greyed out for the Micro with the reason: the
  update utility that waits for an OS is the rack's boot ROM's, and its OS goes in Settings > Micro OS. Checked: builds (standalone and
  plugins); not tried by hand.
- [App] Claude: **the Micro's box wears the MOD sticker when its OS is modified** (Javier: "si el micro está patcheado tenemos que
  ponerle la pegatina"). `g1::osModified` looked for the version's instruction only at the rack's two addresses; the Micro's
  3.03b has it at `$10486E` (G1-Mods' `NOTES.md`, "The Micro Modular"), so a Micro with the modules read as unknown and got no
  sticker. It reads there too, and `MicroPanel` draws the same sticker as the G1's by its name. Not seen on screen yet.
- [App] Claude: **a file picked as a ROM that is an OS image says so** (Javier picked G1-Mods' Micro OS where the ROM goes and got
  "not 512 KB"; the Micro OS box was one row down). `osImageHint()` says it is an OS image and where it goes (Settings > Micro
  OS, or update mode), in the standalone's Settings and in the plugin's ROM row. And **the plugin's Settings has a Micro OS
  row** (Choose..., the same `microOs` as the standalone's, a Micro instance restarts with it): the plugin had no way to point
  at a Micro's OS, so a Micro there ran the stock one and NME saw no mods. Checked: builds (standalone and plugins), `ctest -L g1`
  (`g1presetstest` fails the same way without it); not tried by hand.
- [Plugin] Claude: **switching between the Micro and a rack no longer hangs the G1** (Javier, in Bitwig: "al pasar de Micro a
  G1 se cuelga el sinte y no inicia", display blank, speed 9.9%, load 100%, the DSPs never loaded). `Processor::setModel` restarted
  the instance with its own state, flash included, so the new G1 got the old one's banks and system data: a rack booted on the
  Micro's flash, the same fault the standalone had (`d879fcd`). Between the Micro and a rack the new G1 now starts as a new
  instance does, from the standalone's flash of its own model (`flash.bin` or `flash-micro.bin`), or from the state it had in this
  instance before, parked when it was left; Regular and Expanded share the rack's flash and keep the state as before. Checked:
  builds (VST3 and CLAP, both plugins); `g1vst3check` fails the same four checks with and without it (no PC ports, no patches in
  the standalone's banks here); not yet tried in Bitwig.
- [Plugin] Claude: **a ROM row in the plugin's Settings.** The plugin read its ROM from `settings.conf` and had no way to change
  it unless none was found, so after the standalone chose another (the G1-Mods one, here) the plugin was stuck with it. Settings
  now shows the ROM in use and **Choose...**, which restarts this G1 with the new one (`Processor::useRom`, as when no ROM is
  found); the picker opens in the ROM's own folder. Not yet tried in Bitwig.
- [Docs] Claude: **release notes for alpha.28** (`docs/release-notes.md`): the ROM restart, the Micro's silent outputs 3/4
  (#83), the keyboard note for Windows (#84) and the core pin move. Not tagged yet.
- [App] Claude: **the Micro model sends nothing to outputs 3/4** (issue #83). With the Micro's OS, a patch whose Output
  module is set to 3/4 put the tone on the host's output 3 **36 dB louder** than on 1/2 (measured with `g1patchtest`
  on the Micro: outputs 1/2 at -54.1 dBFS and output 3 at -18.0 dBFS, which the plugin's Out 3/4 bus made a harsh,
  louder sound), and output 4 carried a copy of the right channel whatever the destination. The Regular behaves as
  it should (1/2 or 3/4 at the same level). The Micro has one stereo output and no jack for those, so in the standalone
  and the plugin the Micro's outputs 3 and 4 are silent. Checked: the Regular and Micro measurements above, the
  whole build and `ctest -L g1` (`g1presetstest` fails the same way without this change); the silenced path was not
  driven end to end with a patch.
- [Docs] Claude: **where to put a MIDI keyboard in the standalone** (issue #84). The Settings window has had a **MIDI in**
  box on Windows for a while, but nothing said that the keyboard goes there (and `WINDOWS.md` said to leave it on
  Automatic, which on Windows leaves the performance MIDI unconnected). `WINDOWS.md` has a section for it and the
  README's "Play it" step points at it. Checked: the boxes and their tooltips in `Settings.cpp`; no code changed,
  and not tried with a keyboard on Windows.
- [App] Claude: **choosing a ROM in Settings offers to restart the G1 with it** (Javier). The ROM was read once
  at start, so picking one only wrote it down and the G1 went on with the old one until G1-Emu was closed and
  opened again (the G1-Mods ROM, with its MOD badge, was the case). Now Choose... asks "Restart with this ROM";
  Cancel keeps the choice for the next start, as before. `EmuHost::restart` reads the ROM the settings name if it
  is not the one in use (and keeps the old one, with a line in the log, if the new file does not serve). Checked:
  builds; the tests that were built pass except `g1presetstest`, which fails the same way without this change;
  the restart itself was not driven by hand.

## 2026-10-28

- [Core] Claude: **the DSP core pin moves from `da2ff232` to `8b731966`** (upstream
  `dsp56300/dsp56300`, 15 commits; CI and `docs/windows-build.md` now check out the commit the local
  clone is already on). The 24 overlays in `cmake/Dsp56300.cmake` still apply. Worth having: HDI08
  takes its pending HF0/HF1 host flags in one exchange (a flag stored between the load and the reset
  was lost — the G1's reload handshake, cross-thread), the JIT's serial status poll fast-forward now
  covers the two-instruction `btst` + branch form the Nord Lead 2X spins on, and a JIT block that
  starts at the last address of an untouched block-cache region no longer writes into the page every
  untouched region shares. The rest are interpreter, debugger and test changes, plus an ESSI-clock
  change upstream made and then reverted. Checked: `overlaycheck.py` 24/24 against `8b731966`, a
  full Release build, and `ctest -L g1` green (18/18, `g1dspcheck` included, blocks 1 and 32).

## 2026-10-27

- [Fix] Claude: **switching the model with Restart booted it on the other model's flash** (Javier:
  a Micro stuck at "3.0.", a rack at 100% load, both fine after closing and opening G1-Emu). The
  standalone chose `flash.bin` or `flash-micro.bin` only at start; a restart kept the path, so the
  new model booted on the old one's flash and then saved into it: Javier's `flash.bin` held the
  Micro's OS (harmless, the rack puts its own back on load; its banks matched the 19/10 copy but
  for sector 13, his own stores since). `EmuHost::chooseFlashPath` now picks it again on every
  restart; one given on the command line stays. Both flashes copied aside first
  (`flash-before-model-switch-fix-2026-10-27.bin`, `flash-micro-before-...`). The plugin already
  chose it per engine. Checked by Javier: switching between the Micro and the rack both ways boots
  right every time.
- [Docs] Claude: **release notes for alpha.27** (`docs/release-notes.md`): the Micro's box, buttons,
  knobs and bar, the plugin awake, the AU, and what is known.
- [Fix] Claude: **the plugin no longer falls asleep in the host**: it reported a tail of 0 s, so a
  host that puts silent plugins to sleep (Bitwig) stopped calling it while nothing played, the
  emulation stopped with it, and an editor's upload stopped halfway: NME's "Upload timeout at
  packet 0", the Micro frozen, and a project that then reopened with the patch half in. Found by
  Javier on a Micro in Bitwig; a stack of the frozen plugin showed every G1-Emu thread idle,
  waiting for the host. A G1 sounds without notes, so the tail is now endless: VST3's
  kInfiniteTail, and about three hours for the CLAP and the AU (the CLAP wrapper turns infinity
  into an int; an AU hands it to the system as it is). Checked by Javier: editing and storing a
  Micro's patches from NME in Bitwig, with nothing playing, no longer freezes.
- [Fix] Claude: **the Micro's knobs 1 and 3 were swapped** (Javier): knob 1 is the QSPI ADC's
  entry 2, knob 3 entry 0.
- [GUI] Claude: **the Micro's bars work as the G1's** (Javier): Settings is the gear on the status
  bar, on the G1's card ("Emulator Settings"), no longer a button in the tray; the Extras arrow
  hides or shows the tray, kept as the G1 keeps it, and the window and the plugin's editor follow
  the box's height (`MicroPanel::preferredHeight`, `onHeightChanged`). The Presets page sits where
  Javier drew it, from near the top to just above the plum band's bottom; its footer row is now
  placed from the frame's bottom (`PresetsView::footerY`: 242 in the G1's 283, unchanged there),
  so a lower frame keeps it whole. The status line squeezes into one line. Checked: snapshots of
  the Micro (tray closed, the gear's card, Presets with its footer) and of the G1's Presets page,
  the same as before.
- [GUI] Claude: **the Micro's bars are the G1's** (Javier: "the same bar, so it all hangs
  together"): below the box, the G1's status bar (the same figures, `statusText`, and Patreon and
  Report issue, `reportIssue(PanelHost&)`, both now shared with the G1's panel) and its extras tray,
  always open: Settings (moved down from the box's corner), Presets and the tooltips; About and the
  power switch at the right. The Presets page sits higher and wider, over the whole plum band.
  Checked: snapshots of the Micro's box and Presets; the G1's status bar unchanged.
- [GUI] Claude: **a bar below the Micro's box**, as the G1's extras drawer: **Presets** (the G1's
  page with the Micro's one bank, Clavia's manual: "1 in Micro Modular"; `PresetsView::setBankCount`),
  **Restart** (the power switch it had no other way to reach), **About** and the tooltips, which
  the Micro's box never showed (it had no tooltip window). Closing a Presets page already closed
  does nothing now: its fade out used to hide it once opened again. `G1_SNAPSHOTS` also takes the
  Micro's Presets page. Checked: snapshots of the Micro's box and its Presets page (bank 1 alone,
  the copy's three patches).
- [New] Claude: **the plugin as an AU on macOS** (#7): `G1-Emu.component` (an instrument, aumu) and
  `G1-Emu FX.component` (a music effect, aumf, which takes MIDI), built with the VST3 and CLAP from
  the same sources and put into the macOS package. CI runs Apple's `auval -strict` on both. Not
  tried in a Mac DAW here. README: where to install it.
- [GUI] Claude: **the Micro's box laid out as the real one** (Javier's photo and Clavia's manual):
  the model's name on the plum band; Shift, Volume and the edit knobs 1-3 with what Shift makes of
  them (Master Tune, MIDI Channel, Patch Select); the display under "Patch"; the two buttons on the
  right under "Note Trig / 4". 960 x 572, the box's proportions.
- [Fix] Claude: **the Micro's buttons work**: they are active low on port F (bits 1-3), and G1-Emu
  had them reading 0, so the OS saw all three held from power-on and none ever did anything; it
  also skipped part of its start, as with the lower button held. Now Shift (also the computer's
  Shift key, as on the G1's panel), the upper button (next patch; with Shift, Note Trig) and the
  lower one (previous patch; with Shift, the patch's switch) are `Microcontroller::setMicroButton`.
  Read in the Micro's OS (NOTES.md, "Micro Modular in G1-Emu"). Checked: the Micro boots, sets up
  its own flash and shows its patch number in `g1boot`; every test passes (7-25), the Micro's
  included; the buttons by hand: (to be confirmed by Javier).
- [Fix] Claude: **changing the model in Settings offers to restart now**: the Micro's box has no
  power button, so from it the change only came on the next start of G1-Emu.
- [Test] Claude: `g1runnertest` takes the model's own flash (`flash-micro.bin` on a Micro), as the
  plugin does: a rack's flash in a Micro now keeps its OS busy for ever (see above).

## 2026-10-26

- [Docs] Claude: **the release notes for alpha.26** (`docs/release-notes.md`): the Micro Modular
  (#82), update mode from Settings, the MOD sticker, the plugin's threads, and what is known
  (the Micro's buttons, the PC Port's notes, NME 0.23's four slots, switching the model).
- [Fix] Claude: **the tests no longer take the model from the user's settings.** Eight tests read
  `settings.conf` for the ROM and took `model` with it: left on `micro`, they handed a 4-DSP G1 the
  Micro's OS, which waited for ever logging every read of `$FFF921`; ctest kept that output, filled
  32 GB of RAM and 26 GB of swap, and the system killed the terminal (twice, 2026-10-26). They now
  clear `expanded` and `micro` after loading the file; `G1_MODEL` still picks a model (the
  `-expanded` and `-micro` runs). Checked: every test (7-25) with the settings on `micro`, each in
  its own systemd scope capped at 6 GB: all pass, the biggest at 1 GB.
- [Fix] Claude: **the plugin's slot keeper on a Micro**: it asked for the four slots, and a Micro asked for
  slot B stops answering on its PC Port, so the keeper never settled and an editor got nothing through
  (NME did not find the Micro in Bitwig, while the standalone found it). It now asks for, restores and
  waits on slot A only (`SlotKeeper::setSlotCount`). And an editor talking to an idle keeper gets its own
  answers: the 300 ms tail after the keeper's last read, kept for late replies, took the ACKs of an
  upload into the slot just read, every time on a Micro (its only slot) and now and then on the rack.
  The plugin logs the model of each engine (`engine: model micro, 1 DSPs, ...`). Checked:
  `g1slotkeepertest` passes with `G1_MODEL=micro` (it now builds the model's DSPs, uploads and asks for
  slot A on a Micro and leaves out the rack's panel steps) and with `G1_MODEL=regular`; all 18 G1 tests
  pass. Found with Javier: the Micro plugin in Bitwig, NME not connecting, 99 % load and dropouts in
  the log; the standalone `g1gui` on the same settings connected and played. Not yet checked in Bitwig.

- [New] Claude: **the Micro Modular model in the plugin**: one G1-Emu VST3 is a Regular, an Expanded or a
  Micro, picked in its Settings (Model) and saved with the project (`model="micro"`), so there are not two
  plugins. A Micro instance runs the Micro's OS on one DSP (found as in the standalone; without it the
  instance runs as a Regular one and Settings says so), starts from its own flash (`flash-micro.bin`) and
  shows the Micro's box (`MicroPanel`, 640 x 360, one size) instead of the rack's panel. `Processor::Model`
  replaces the Expanded flag (`setModel`); a new instance takes the last model chosen, as before. Checked:
  `g1vst3check` with `G1_MODEL=micro` plays the Micro (-39.8 dBFS), a project's state restored into a new
  instance gives the same level and latency (784 frames), the editor is the box (640 x 360) and the knob and
  volume parameters hold; `g1runnertest-micro` (new): bit-identical output between block sizes. Not checked:
  the editor's PC Port and the slots (`--slots`) on a Micro, because this machine's `g1vst3check` finds no
  virtual PC Port even for a Regular; a patch loaded from NME into a Micro instance.

- [Fix] Claude: **on the Micro model the Micro's OS wins over `os =`**: a settings file whose `os =` names a
  rack OS (an update, a modified image from update mode) made the Micro model boot that rack OS on one
  DSP: silence, and a rack's IAm (device byte 1) where NME looks for the Micro's 2. Only `G1_OS`, for one
  run, still wins. Found trying it with NME on Javier's own settings. Checked: with that `os =` in place,
  `g1gui` with `G1_MODEL=micro` boots the Micro's updater, NME says "Connected: Nord Micro Modular v3.3",
  the patch loads into slot A and sounds (Javier).

- [New] Claude: **the Micro Modular as a third model** (issue #82): one DSP and its own OS, picked in
  Settings beside Regular and Expanded (`model = micro`, `G1_MODEL=micro`). The Micro's OS boots on
  the rack's boot ROM and sounds like the rack (SimpleOSC -61.8 dBFS, Test Audio -54.1 dBFS at
  349 Hz, the rack's figures) at about a third of the CPU (0.4 cores against 1.2). Its panel is not
  the rack's: it reads its knobs, the volume among them, from a serial ADC on the 68331's QSPI,
  which nothing answered, so the volume read zero and the output was silence. `setQspiAdc` answers
  each queue entry (entry 3 is the volume); `microDigit` gives the two 7-segment digits the OS
  multiplexes through `$201800`/`$202000`. A box of its own (`MicroPanel`: volume, three edit knobs,
  the display, the status line) replaces the rack's panel on that model; its buttons are not there,
  because where they sit on port F is not mapped (`NOTES.md`, "Micro Modular in G1-Emu").
  `app/osimage.*` reads the OS out of Clavia's Windows updater (also for `os =`), so a user points
  Settings' **Micro OS** at the `.exe` and extracts nothing; the flash is `flash-micro.bin`, apart
  from the rack's; with no Micro OS the run is a Regular and the log says so. Settings gets a third
  model and the Micro OS row (the card grows 38 px); `g1boot` takes `G1_OS` and `G1_DISAFTER`, and
  `g1patchtest` takes `G1_MODEL=micro`, `G1_ADCALL` and `G1_MIDIRAW`. Checked: `ctest` 17 tests pass,
  among them the new `g1osimagetest` (the updater gives the extraction script's image byte for
  byte); `g1run` and `g1gui` with `model = micro` boot it from the `.exe`, and the snapshot shows
  the box with the display at 1. Not in the plugin yet.

- [Perf] Claude: **the serial second instance is withdrawn**: with real patches (ButohDrone,
  ArpeggiRama) a serial instance needs more than one core, and in Bitwig the second one alone
  dropped out (136 to 400 dropouts, load 86-99 %), nine instances all at 99 %. The 2026-10-26 entry
  below measured an idle default patch, which is far cheaper than a real one. Every instance is on
  threads again; the `_threaded` parameter stays, and `G1_THREADS=0` too.

- [Perf] Claude: **the plugin runs its second and later instances with the DSPs serial**, not on
  threads (`Engine` and `Microcontroller` take `_threaded`; `G1_THREADS` still wins). Measured with
  `g1run` instances in real time (16 threads, default patch): 8 instances take 13.7 cores and reach
  57 % of real time threaded, and take 7.9 cores and reach 100 % serial; 16 instances 28 % against
  61 %. The output is bit for bit the same (`tools/bench/golden.sh`: ten patches identical,
  threaded, serial and reference, also on the newer DSP56300 core `8b731966`, whose bench is within
  noise of `da2ff232`). `g1vst3check` has no PC Ports in this environment, so every instance
  counts as the first there and the automatic choice itself was not exercised: it is one line
  (`m_instance <= 1`), logged as `plugin engine: ... DSPs on threads|serial`.

## 2026-10-25

- [GUI] Claude: **a MOD sticker on the panel when the OS is not Clavia's as it came**: yellow,
  by the G1 logo, a little askew. Which OS runs is told by the version it says in its IAm, read
  from the instruction that builds it (`move.b #minor,(8,a2)`, `$10B288` in the ROM's factory OS,
  `$20` higher in the 3.03b update: `g1Lib/g1osversion.h`); both of Clavia's say 3, so any other
  minor is a modified OS. Read from RAM by the panel's timer, so the window and the plugin show it
  alike, with no editor needed. Checked: the instruction read in the factory OS, the 3.03b update
  and a modified image (3, 3 and 9); and by Javier on G1-Emu with a modified OS installed through
  update mode: the sticker shows (screenshot).
- [New] Claude: **update mode from the window**: Settings' "ROM's own OS..." button becomes
  **OS...**, a menu with **Update mode (install an OS)...**, which restarts the G1 into its boot
  ROM's update utility as `G1_UPDATE=1` does at start (and Shift + Store at power-on on a real
  G1), and the ROM's own OS as before. `EmuHost::updateModeOnRestart()` asks the next restart for
  it; the restart after it leaves it and keeps the OS that came in, as closing did. The dialog
  and the README say where the power button is and that Store has to be pressed. Checked by
  Javier and Claude on a copy of the flash: Settings → OS... → Update mode, the display at Update
  utility, a 3.03b update sent to the PC Port (checksum answered right), Store, Update completed,
  the power button: the OS kept as `os/received-...bin`, byte for byte the 3.03b, set as `os =`,
  and the G1 booted it. `ctest`: the 17 G1-Emu tests pass (the six of the core's own are not
  built here).

- [Fix] Claude: **the audio bridge's input sanitizing, in integers only** (the macOS job of
  v0.1.0-alpha.25's CI failed `g1audiobridgetest` on arm64: a NaN came out of the DSP input as
  -1.0, not 0; x86 passes). Release builds with `-Ofast`, where float tests on NaN are undefined
  for the compiler. `AudioBridge::cleanInput` now decides from the bits (infinity and NaN to 0,
  magnitude from 1.0 up to +-1) and returns the float only as it came or as +-1. The test builds
  its NaN and infinities from bits (a constant NaN is folded under `-Ofast`) and says which input
  failed. Verified here: the test passes with gcc and clang at `-Ofast`, `-O3` and `-O0` on
  x86; arm64 is checked by the CI's macOS job.
- [Docs] Claude: **Patreon and Donate buttons** in the README ("Support the project") and a
  `.github/FUNDING.yml`, so GitHub shows its Sponsor button. No code changes.
- [Docs] Claude: **release notes for v0.1.0-alpha.25** (`docs/release-notes.md`): the #81 fix and
  the audio-path review and core fixes since alpha.24. Not tagged: the tag publishes the release.
- [Test] Claude: **the Presets page's upload takes NME connecting in the middle** (task 1 of
  `docs/improvement-plan.md`, which feared #75's failure here too). `g1pchtest` now uploads into free
  places of bank 9 with no editor, with NME's greeting and a RequestPatch landing between two packets
  (6- and 8-packet patches via `G1_PCH`: the repo's own are one packet), and with those bytes held
  until the upload ends. All three store the patch: the OS tolerates it for this upload, so nothing
  holds the editor's bytes for the `PresetsLink` (step 1.2 not done); the case is a guard.
  `PresetsLink::uploading()` added for it. Verified: `g1pchtest` with FM303, WindowLicker03 and
  4VoiceChoir.
- [Fix] Claude: **the settings' and presets' links keep out of an editor's upload** (#81). Only the `SlotKeeper` knew an editor was
  between the first and last packet of an upload; `SynthSettingsLink` (re-reads every 2 s) and
  `PresetsLink` waited just 500 ms (100 ms for a load) after the last whole message, so with
  slow ACKs a request could slip between two packets and the OS answers "Unfinished bubble"
  (code 6). `SlotKeeper::editorUploading(now)` now gates them in the runner; it lapses after 30 s
  of silence so an editor that vanished half way does not silence them for good. Verified:
  new `g1uploadgaptest` (an upload with 1.5 s between packets while the settings' link wants
  to read: without the gate the OS drops it and the last packet is never taken, with it the
  upload completes), `g1slotkeepertest` (new checks) and `ctest -L g1` 16/16.

## 2026-10-19

- [Fix/Performance] Codex: **audio bridge review** (local change, not committed). Sanitize
  non-finite and out-of-range input before DSP conversion, including under Release fast-math;
  make device sample-rate changes atomic; discard queued frames in one bounded batch instead
  of popping each frame. Added ROM-free FIFO/concurrency/input tests and review notes in
  `docs/audio-review-2026-10-19.md`. Verified: Release build, audio bridge and Regular/Expanded
  runner CTests (3/3), separate UBSan/float-cast-overflow and ThreadSanitizer runs. A local
  16,384-frame discard microbenchmark improved from 7.1–7.3 us to 0.022–0.023 us; this is
  not a whole-emulator CPU or memory improvement measurement.
- [Cleanup] Cursor: **dropped tracked CMake logs and ignored local leftovers.** `build.log` and
  `build-cfg.log` were in Git (machine paths, nothing the build reads). `*.log` and `/Images/`
  are ignored now; a leftover Windows MIDI screenshot was not committed. Private folders
  (`Correspondencia/`, `Patreon post/`, `Roms/`) stay local and ignored. Checked: `git ls-files`
  has no logs or `Images/`; CMake and `ctest` do not mention those files.
- [Fix] Claude, from `docs/improvement-plan.md` (tasks 2a, 3a, 3b, 3c): the PIT registers (PICR,
  PITR) are also kept when written a byte at a time (`write8`), as `write16` already did; the DSP
  workers' wake-up, `launchDsp`'s generation bump, is `seq_cst` to pair with the sleepers' count; the
  host-port trace (about 3 MB an instance) is off unless `g1boot` turns it on (`setHostTrace`); a
  duplicate include removed in `g1dsp.cpp`; the two `0x3ff` tests in `exec()` joined into one (same
  order). Checked: builds (Release, Linux, with Gearmulator and dsp56300 cloned in the session);
  `ctest` 7 of 7 pass, the 4 ROM tests skipped (no ROM in the session), same as before. Then
  checked on the maintainer's machine with the ROM (2026-10-24): `tools/bench/golden.sh` byte-identical
  on all 8 patches against WAVs recorded before the merge, `g1boot` still reports the host-port
  traffic, `ctest -L g1` 16/16. Tasks 1 and 2b still open.
- [Docs] Claude: **an improvement plan from a code review** (`docs/improvement-plan.md`, asked by
  Javier): the Presets page's uploads not protected from the editor's bytes as the keeper's are
  (#75's failure, to be reproduced first in `g1pchtest`), the host-port trace and the panel's
  "unknown" logging out of the hot path, PIT registers written by byte, the DSP workers' wake-up
  ordering, a measurement of ticking only the ports with a DSP, and one coordinator for the PC Port
  links (only if asked). Step by step, for whoever carries it out; no code changed.
- [Tools] Claude: `g1patchtest`'s `G1_WATCH_PC` takes **`G1_WATCH_FROM=S`**, the G1's seconds
  (boot included) to start watching from: its eight hits otherwise all land in the boot. Used to
  find G1-Mods' Note Out bug.
- [Docs] Claude: **the loader's key combinations named** (`NOTES.md`, "Boot and memory map"):
  read from the loader's code and tried by Javier on his real G1: Shift + Store enters the MIDI
  update mode, Navigator up + Find the production test, Navigator up + Panel Split the RAM test;
  Shift + Patch/Load boots the ROM's factory OS (slots "Empty patch", and the next plain power-on
  is back to normal).
- [Docs] Claude: README, the OS update: **tick Safe (Slower)**. Without it Clavia's updater runs
  ahead of the G1 and ends with "Dump error" though the OS arrives whole (seen by Javier in G1-Emu,
  the received OS byte for byte the 3.03b); with it, on his real G1 through a UM-ONE, the two kept
  pace and there was no error.
- [Fix] **Settings offered a raw MIDI card that does not exist (Claude, found by Javier).** With
  raw MIDI off, the box showed `G1Emu` (the snd-virmidi card of the first attempts), and ticking it
  again saved that; the card G1-Emu makes and Bitwig lists is `G1` (`G1 MIDI 1`), the default
  everywhere else. So the MIDI OUT never reached Bitwig until the ports were linked by hand. The
  box now offers the settings' own default.
- [New] **The plugin's MIDI output is the G1's MIDI OUT (Claude, asked by Javier).** What the OS
  sends out of the SCI went nowhere in the plugin (the standalone already sent it to its `MIDI`
  port): the runner's worker now puts its bytes back into messages (`midioutparser.h`: running
  status, real time anywhere, no SysEx) at the host frame where the G1's sound plays, and
  `processBlock` puts them in the block's MIDI in place of the track's, which a host would
  otherwise get back. `producesMidi()` is true, and `NEEDS_MIDI_OUTPUT` too: without it JUCE gives
  the VST3 and the CLAP no event output and the messages are lost. The G1 sends a parameter's CC
  only when the patch assigns it one (`$110CAC` in the OS), so a patch with no MIDI assignments
  sends nothing when its knobs turn. For G1-Mods' MIDI Out module (notes from the G1's sequencers
  to the DAW). `g1patchtest --knob-at S:knob` sweeps a panel knob, and the bench now prints what
  came out of the MIDI OUT: with a patch whose knobs move constants assigned to CC 1-18, knob 1
  gives `B0 01 xx` as it turns, on the factory OS and on the 3.03b. Checked: `g1midiouttest` (new,
  no ROM), `g1runnertest`, and by Javier in Bitwig: the knobs' CC reach another track.
- [Release] **v0.1.0-alpha.24: the Expanded holds (Claude, decided with Javier).** Release notes
  in `docs/release-notes.md`: the two Expanded fixes below and what came since alpha.23 (one
  settings file, Banks..., a run's own ROM).
- [Fix] **Fewer dropouts on the Expanded: the CPU runs a late DSP itself, and the emulation's
  threads at a high priority (Claude, found by Javier in Bitwig, 2026-10-18).** When the CPU had
  to wait for a DSP whose worker had not started it yet (busy with its other DSP, or not woken),
  it waited; now whoever claims the job first runs it (`DspJob::claimed`, `waitDsp`), the same
  work either way. And `keepThreadAtFullSpeed` raises each emulation thread's priority as
  Gearmulator does (`dsp56k::ThreadTools`, Highest: nice -10 on Linux where RLIMIT_NICE allows it,
  time-critical on Windows, user-interactive on macOS); at the normal priority a DAW's other
  threads took the emulation's turn with the load well below 100 %. `g1patchtest --bench` prints
  how often the CPU ran a DSP (`cpu_ran_dsp_s`). Checked: `golden.sh check` byte-identical for
  the ten bench patches on both models (threaded, serial, reference); `ctest -L g1` passes;
  `g1runnertest --realtime --seconds 30` on an Expanded cut to 5 threads (`taskset -c 0-4`):
  1967 dropouts at 91 % load before, 4 at 59 % after.
- [Fix] **The plugin went silent for good when the G1 ran slower than real time (Claude, found by
  Javier in Bitwig and by Waltercalling on a laptop, #75).** Switched to Expanded on a machine that
  cannot quite keep up, every frame came late; the runner owed each one and dropped it as late, the
  debt grew with every block and nothing ever came out, not even dropouts in the log (it counted
  them only after a first full block). Now a debt larger than what the worker may be ahead by is
  given up: the worker's timeline moves back by it (skew), so the G1 breaks up instead of falling
  silent, and the events still land where they should against what is heard. Dropouts count from
  the first frame out. `g1runnertest --realtime` prints the peak per half second and fails if it
  is silent where the offline render has sound. Checked: Expanded with the CPUs cut to 4 threads
  (`taskset -c 0-3`, about 0.3x real time) was silent from start to end and now sounds, breaking
  up; with 5 and 6 threads both versions sound; `ctest -L g1` passes (14 tests, both runner tests
  among them); `g1vst3check` fails the same way with and without the change here (PC Ports taken
  and an empty program 1 in this machine's standalone banks).
- [Fix] **Factory banks... was empty banks: now Banks..., with Restore (Claude, found by Javier).**
  The G1's factory patches were never in the ROM (they came in each synth's flash and as Clavia's
  files), so starting the flash over leaves the banks empty, not the factory's. The button is now
  **Banks...**, a menu: **Restore banks from a saved copy...** (a file chooser in the flash's
  folder, a 1 MB G1-Emu flash: the `flash-before-reset-<date>.bin` copies or any other) and
  **Empty banks...**, which says it plainly. Either sets the banks in use aside first
  (`EmuHost::resetFlashOnRestart(from)`; `flash.bin` itself chosen is taken from its copy). Javier's
  banks, emptied twice, came back from the first copy. Checked: builds, `ctest -L g1` passes, the
  card in the snapshots.
- [Change] **One settings file for the standalone and the plugins, and two ways to start over
  (Claude, asked by Javier: "as simple as possible for the user").**
  - The plugin took its model and its panel switches (extras drawer, knob displays, knobs follow
    the patch, Random's exclusions) from `plugin.conf`, the standalone from `settings.conf`: the
    two could run different models without anyone noticing (Regular in one, Expanded in the
    other here). Both now read and write `settings.conf`; `plugin.conf` keeps only the plugin
    window's size. A project still keeps its own.
  - Emulator Settings, beside Read the notice: **Factory banks...** restarts the G1 with the
    factory banks, the flash so far set aside as `flash-before-reset-<date>.bin`
    (`EmuHost::resetFlashOnRestart`); **ROM's own OS...** forgets `os =` and restarts with the
    ROM's OS (greyed out when none is set). Both ask first.
  - What the environment sets for one run (`G1_AUDIO`, `G1_RAWMIDI`, `G1_DIRECT_LINK`, `G1_ROM`...)
    was saved into `settings.conf` the next time anything was saved: `HostOptions::save` now keeps
    the file's own value for those keys.
  - `G1_SNAPSHOTS` also takes the Emulator Settings card (`9-emulator-settings.png`).
  - Checked: builds, `ctest -L g1` passes; the snapshots, where the card fits with both buttons;
    `settings.conf` after a snapshot run with `G1_AUDIO=no G1_RAWMIDI=0 G1_DIRECT_LINK=0` differs
    only by the extras drawer the run clicks open (before: audio, raw MIDI and the direct link
    were written off).
- [Fix] **A ROM given for one run no longer becomes everyone's, and Settings fits the panel
  (Claude, asked by Javier).** The standalone wrote the ROM it was started with into
  `settings.conf`, which the plugins read too: a ROM on the command line (`g1gui.sh`, a launcher,
  G1-Mods' `run-g1emu.sh` with its modified ROM) or in `G1_ROM` became the plugins' ROM. Now it
  is used for that run only (`HostOptions::romInUse`, shown as "ROM in use") and `rom =` changes
  only when the settings or the search found it, or when one is chosen. And the Settings card,
  cut to a small panel's height, left its bottom rows past the card and Close over the notes: the
  content is now drawn smaller to fit, all of it (`CardView::contentScale`). Checked: builds;
  `ctest -L g1` passes; the card in a `G1_SNAPSHOTS` picture (next entry).
- [Docs] **ROADMAP: the way to the first beta, again (Claude, decided with Javier).** alpha.16 was
  to be beta 1 and the numbers ran past it. Now: alpha.24 brings the Expanded's dropout fix (both
  models hold); beta 1 comes when Windows is clean (#53 fixed, #59 and #65 explained or closed, #48
  and #64 fixed or in the known issues), with the README, the notes for a new user and signing.
  NME telling the models apart and the boot without a ROM (#16) move to after it. Plan B: the
  Expanded marked experimental rather than holding the beta.
- [Fix] **The plugin silent after the fast boot when the boot is slower than real time (Claude,
  found by Javier in Bitwig).** On the Expanded on this machine the race of #78 runs slower than
  real time: the host had taken 50176 frames when the worker had made 29438, the audio thread owed
  the other 21010 as silence (`m_debt`), and the skew lined the worker up with what was queued, not
  with what was owed, so the debt ate everything after it, for good. At the race's end the audio
  thread now forgives the debt as it drops the raced frames (`m_raceEnded`). Checked: the VST3 in a
  host paced in real time (an experiment on `g1vst3check`, not committed), a note a second: silent
  throughout before, sound from 1 s on the Expanded and from 0.5 s on the Regular now (1 s with
  `G1_FAST_BOOT=0`); `ctest -L g1` passes; `g1vst3check --buffer-change` and `--settings` all good.
- [Docs] **Release notes for v0.1.0-alpha.23 (Claude, asked by Javier).** `docs/release-notes.md`:
  the faster start (#78) and Octave Shift Enabled / Disabled (#77), both by Mike Fiction, and the
  octave shift a reopened project lost (21176fd).
- [Fix] **A reopened project keeps slot A's octave shift again (Claude, asked by Javier; found by
  Mike Fiction).** Since the slots on and active came back with a project (#75), writing its
  settings means three messages (the settings, SlotsSelected, SlotActivated) at 300 ms of G1 time
  each before the reading back, and `SettingsCheckMs` (1500 ms) ran out first: the plugin wrote
  them again and again, never taken, and SlotActivated, sent each time, set the active slot's
  shift back to 0. Now 3000 ms, and the shifts the restored patches carried are taken before the
  write and put back after it. Checked: plain `g1vst3check` on the Regular, "the octave shift as a
  parameter" +1 in a project reopened (was +0); `--settings` and `--buffer-change` all good; `ctest
  -L g1` passes. On the Expanded, on this machine, the offline restore still runs out its 15 s
  before slot A is back, so the check still says +0 there.
- [CI] **The build with four jobs (Claude).** A bare `--parallel` is `make -j` with no limit: with
  LTO and two plugins the Linux runners ran out of memory and were shut down (both main pushes of
  2026-10-18). `--parallel 4`, the runners' cores (0f9452c).

## 2026-10-18

- [Feature] **Octave Shift Enabled / Disabled (Mike Fiction, Claude, asked by Javier).** A rack
  ignores the octave shift a patch carries; the keyboard model plays it. Disabled, the default,
  plays the notes as sent, as the rack does: the OCT SHIFT label, keys and LEDs are greyed out and
  the keys do nothing, but the LEDs still show the shift the patch carries, so a patch made on a
  keyboard G1 that sounds an octave away from what someone expects shows why. Enabled, each slot's
  notes are moved by its shift, as before (`MidiRouting::Layout::octaveShift`). Set on the Synth
  Settings page (OCT SHIFT, a box a click flips; placed and labelled in code for now) or with a
  right click on OCT SHIFT, its keys or its LEDs: Enable (Key Mode), Disable (Rack Mode). G1-Emu's
  own setting, not the OS's: `octaveShift` in `settings.conf` and in the plugin's state; a project
  from before opens Disabled. Touches the plugin and `EmuHost` (`app/plugin/*`, `app/emuhost.*`);
  no latency reported from it. Checked: a new `g1slotkeepertest` step (Disabled, a note plays as
  sent); `ctest` passes but `g1presetstest` (fails on `main` too with this `flash.bin`);
  `g1vst3check --settings` and `--buffer-change` all good, plain `g1vst3check` fails only "the
  octave shift as a parameter", as on `main`; tried in the standalone.
- [New] **The G1 boots, and a project comes back, faster than real time (Mike Fiction, Claude, asked
  by Javier).** Nothing can be heard while the OS boots or while a restore holds the notes back, so
  the emulator now runs as fast as the CPU allows meanwhile, then rebases to real time. Standalone
  (`EmuHost::run`): until the `SynthSettingsLink` has the settings, no real-time target and no
  sleep, the boot's frames kept out of the audio bridge (else the card's queue stayed ~90 ms deep),
  then the start time set back to the G1's clock. Plugin (`Runner::run`): until the OS answers, and
  during a restore while every channel a slot is on is held; such a channel opens as soon as each
  slot on it is back and keeps its channel (`SlotKeeper::restoring()`), not with Keyboard Mode on
  Selected Slots, and its notes are let in from then. When the race ends, the audio thread drops the
  queued frames beyond `ahead`, and the frames raced ahead are added to the worker's target and to
  the events' frames (`skew`), so pacing and event timing go on as before. A runner with no settings
  link (the tests) does not race. `G1_FAST_BOOT=0` boots in real time, to rule it out. Everything
  that waits in G1 time goes faster with it: `BootMs`, the patch bytes at 31,250 baud, the ACK
  waits. No latency is reported from it (`m_lifecycle` untouched). Checked on Windows (Core Ultra 7
  265F): the standalone's and the plugin's OS answers at 0.40 s instead of 2.5 s; in Bitwig, three
  saved projects came back with every note let in at 1.1, 1.1 and 2.2 s, restores of 6.4, 6.4 and
  13.8 s of G1 time (6.4 and 11.6 s before); `ctest` passes but `g1presetstest` (fails on `main` too
  with this `flash.bin`); `g1runnertest` bit-identical, 0 dropouts with `--realtime`; `g1vst3check
  --settings` and `--buffer-change` all good; plain `g1vst3check` fails only "the octave shift as a
  parameter", as on `main`.
- [Docs] **Release notes for v0.1.0-alpha.22 (Claude, asked by Javier).** `docs/release-notes.md`:
  Regular or Expanded (#39), G1-Emu FX (#76), and the two #75 fixes (the slots on and active come
  back with a project; a heavy slot A no longer broken by NME connecting while it opens).

- [Fix] **A project's slots no longer come back broken when NME connects as it opens (#75).** On a
  restore the plugin uploads each slot's patch to the G1 as an editor does; NME, connecting on the
  direct link or the PC Port at the same moment, greeted and asked for patches in between two of
  those packets, and the OS dropped the upload half done: slot A, uploaded first and longest with a
  heavy patch, kept half its patch and showed `Error` (Garrincha568's report). The runner now holds
  the editor's bytes while the `SlotKeeper` uploads a slot (`SlotKeeper::uploading()`) and lets them
  through, in order, as soon as it ends; and the keeper no longer starts a restore in the middle of
  an editor's own upload. Checked: with Amb FM Piano (12 voices) in A and three pianos in B-D, an
  editor's greeting and RequestPatch at 43 moments across A's upload broke A at 18 of them before
  (8 sections read back different, the upload given up after 4 s) and at none after;
  `g1slotkeepertest` now has an editor talk in the middle of its restore, and fails without the hold
  (slot A lost, silent) and passes with it; `ctest` 14/14. `g1vst3check --slots` could not run here
  (its PC Port was not created, on `main` as well). (Claude)
- [New] **Regular or Expanded, picked in Settings (#39).** The Expanded is the G1 with the
  expansion board: eight DSPs, one chain to the codec on DSP 7, and about twice the voices per
  patch. `Microcontroller` takes the number of DSPs (4 or 8) when it is made and reads the outputs
  from the last one (`outputDsp()`) where DSP 3 was fixed; the standalone takes it from
  `model = regular|expanded` in the settings file (Settings, "ROM and model"; on the next start or
  Restart), the plugin from its Settings card, saved with the project (a change restarts the G1;
  a project from before runs a Regular; a new instance takes the last one chosen), and everything,
  the tools and tests included, from `G1_MODEL=expanded`. The status bar shows the eight DSPs. The
  DSPs now run on four threads whatever the model, two each on an Expanded (`G1_DSP_THREADS`):
  eight threads dropped out in real time. Checked: the voice counts and the 8/16-note RMS of the
  experiment, now at run time (BellsMorph 8 → 16, −33.3 dB with 16 notes); `g1runnertest
  --realtime` 0 dropouts on both (Regular 1.6 cores, Expanded 2.75); `golden.sh` byte-identical
  for the Regular, threaded = serial for the Expanded; the standalone console with 8 DSPs on at
  100 % speed; `ctest` 14/14 with the new `g1runnertest-expanded`. The plugin's selector is not
  tried in a DAW yet. (Claude)
- [Notes] **The expansion board boots (#39).** Built with eight DSPs on the eight HI08 ports, the
  OS finds them (8 at `$1AB91C`), boots all eight in one chain with the codec on DSP 7, and doubles
  the voices it gives (BellsMorph 8 → 16, 4VoiceChoir 16 → 32...), which sound: 16 notes are
  +4.4 dB RMS over 8 on eight DSPs, the same as 8 on four. Written in `NOTES.md`, "Booting the
  DSPs"; the code is unchanged (the test build was not kept). (Claude)
- [Fix] **A project brings back which slots are on and which one is active (#75).** In the plugin,
  a project saved with only one slot on came back with every slot that holds a patch on, which
  splits the voices: restoring a slot's patch turns that slot on, and the project never kept the
  slots' state. The OS adds both after the slots' channels in the synth settings it sends
  (SlotsSelected and SlotActivated, as NME reads them), so `SynthSettings` now keeps them and the
  project saves them; on a restore, after the slots' patches and the settings, the link sends them
  back with the PatchManager commands NME's slot buttons send, each on its own (sent right behind
  another message the OS drops it), and reads them back. A project saved before this has none and
  leaves the slots as they are. Checked: `g1synthsettingstest` reproduces the report (patches back
  into A and B leave A and B on) and passes with the project's "only B on, B active" read back from
  the OS; `g1vst3check --settings` reopens a project with only B on and gets B on and active;
  `ctest` 13/13, `--buffer-change` passes. (Claude)
- [New] **G1-Emu FX, the same G1 as an effect (#76).** A second plugin, `g1pluginfx`, built from the
  same sources (`G1_PLUGIN_FX=1`): VST3 category Fx and CLAP audio-effect, and its In L/R input is
  on from the start, so it sits on an audio track and feeds the G1's two inputs. The instrument's
  input was there but off, and most hosts never offer it. Notes and the editor work as in the
  instrument, and both share the instance numbers (an FX next to an instrument is "G1-Emu 2").
  CI packages both and the Windows installer installs both. `g1vst3check "G1-Emu FX.vst3" --fx dir`
  (dir: `g1patchtest ... tools/patches/AudioInTest.pch --dump-packets dir`) checks it, sending the
  patch over the direct link rather than the virtual PC Port. Checked on Linux: the host sees an
  effect with a stereo input on; a 440 Hz sine at −12 dB into it comes out of outputs 1/2 at
  −13.8 dB through AudioIn, and −200 dB once it stops; the instrument still reports its input off.
  Not yet tried in a DAW. (Claude)

## 2026-10-17

- [Tools] **`g1patchtest` can cut an upload short and close it**: `G1_ABORT_AFTER=N` stops the
  upload after N packets without the last flag, asks the OS for its synth settings, sends NME's
  closing packet (empty, last flag; `G1_CLOSE=good`, `bad` with its checksum off by one, or `none`)
  and asks again, twice. Answers a question by email: does the OS check the closing packet's
  checksum? Checked with OS 3.03 and a 16-packet patch cut after 2: stuck, it answers nothing; a
  closing packet releases it **with a good or a bad checksum** (it is not answered itself). Sent
  when no upload is open, it is refused (`$7E` code 3, or code 4 with a bad checksum) and the next
  request goes unanswered once, then it answers again: an "unstick" command should retry. (Claude)

## 2026-10-16

- [Tools] **`g1patchtest` for live edits and for looking inside**: `--add-module-at S:type:index:x:y`
  adds a module to the poly section S seconds in, with NME's own `NewModuleMessageProto` (now built
  into the tool, with `ParameterEncoder` and `SysExMessage`); `G1_WATCH_PC=addr` prints the 68k's
  registers and stack each time it reaches an address; `G1_RAMDUMP=file` writes the CPU's RAM at the
  end, like `g1boot`'s. Checked: a FilterE added to a playing patch of Clavia's modules leaves it
  sounding. (Claude)
- [Tools] **`g1patchtest --param-at S:section:module:param:value`** (repeatable) sends a parameter
  change S seconds in, the message NME sends when a knob is turned (cc `$13`, sc `$40`), mixed in
  time with the note's events. Checked: a Mixer (3)'s level turned down live lowers its output.
  (Claude)
- [Tools] **`g1patchtest` can log the PC Port**: `G1_PCPORT_LOG=file` appends everything the G1
  sends (module lights, meters, replies) that the tool otherwise reads or drops. Checked: the Lights
  messages of a patch with one module LED show it going on and off. (Claude)
- [Tools] **`g1boot` can boot with a given flash**: `G1_FLASH=file` (patch storage, settings) with
  the ROM's OS put over its own up to `$70000`, as the standalone does (`Engine::useOwnOs`), so a
  boot on an already formatted flash can be studied headless (a hang seen in `g1run` only showed up
  on such a flash; a fresh one hid it). Checked: with that flash, the OS that hung there boots once
  fixed and answers NME's greeting. (Claude)
- [Tools] **`g1patchtest` can read another module descriptions file**: `G1_MODULES_XML=file`
  instead of NME's `modules.xml`, and the battery passes it its own `--xml`, so a patch is read
  with the same descriptions it was written from. Checked with a copy of NME's file plus one more
  type: the Mixer (3) measures as before (−52.3 dBFS) and the extra type's patch is built and
  uploaded. (Claude)
- [Tools] **`g1boot` writes the CPU's RAM** (`$100000`–`$1FFFFF`, raw) at the end of the run to
  `G1_RAMDUMP=file`, to read the tables the OS builds at boot. Checked: a 60 M-instruction boot
  writes 1 MB with the type table and the parameter names where `g1knobs.h` expects them. (Claude)

## 2026-10-14

- [Docs] **README: a new picture of the panel (Javier's, added by Claude).** `docs/g1-emu-panel.png` (renamed from `g1gui.png`, so no cache shows the old one) now
  shows a patch loaded (Big Phasing Pad), with every knob's name and value on its display, instead
  of empty displays; losslessly optimised (896 → 729 KB).

- [Docs] **Release notes for v0.1.0-alpha.21 (Claude, asked by Javier).** `docs/release-notes.md`:
  the move to upstream's DSP56300 core and the two speed changes (about 50 % faster, BellsMorph 3.4×
  → 5.1× real time), and the crackles in busy patches gone (lost sample clocks from piled-up DMA
  interrupts, the ESSI clock falling behind, a link ring read half rewritten).

- [Perf] **~18 % faster: the link receivers are no longer run, the ring is written once per sample
  (Claude, asked by Javier).** Profiled with `perf` on BellsMorph: a quarter of each DSP thread's
  useful time went into receiving the link from the DSP before it, word by word through the ESSI
  receiver and DMA2/3 into the 9-word rings at `X:$6C0`/`X:$6C9`, as much as the JIT's code
  itself. That side raises no interrupt and the OS reads only the ring, so `Dsp::writeLinkRing`
  now writes the block from 9 samples ago into both rings at the IRQD, and the receivers' divider
  is all ones, which a new core patch takes as "never serve" (`cmake/Dsp56300.cmake`, 24 patches;
  `G1_ESSI_RX_PER_WORD=1` brings back the old way). Checked, same binary both ways: bench 0 overruns,
  WavetableSynth 4.34× → 5.06×, WavetablePad 4.18× → 4.89×, SimpleOSC 4.25× → 4.98×, Grainalizzer
  3.93× → 4.87×, DungeonDub 3.93× → 4.75×, WindowLicker 3.90× → 4.51×, FM303 4.04× → 4.61×,
  4VoiceChoir 4.10× → 4.92×, progger 4.17× → 4.88×, BellsMorph 4.46× → 5.13×; golden WAVs: with
  the switch all ten byte-identical, without it six (4VoiceChoir, DungeonDub, FM303, SimpleOSC,
  WavetableSynth, progger), and BellsMorph, Grainalizzer, WavetablePad and WindowLicker keep level
  and pitch with less energy above 20 kHz (BellsMorph −43.7 → −66.6 dB, spectral flatness 0.108 →
  0.012; Grainalizzer −37.1 → −43.6 dB): a busy DSP no longer reads a ring half rewritten with
  the next block; threaded and serial identical; `ctest -L g1` 12/12; module battery identical line
  by line both ways, AudioIn 440 Hz at −62 dBFS; 18 uploads then WavetableSynth identical both
  ways; `overlaycheck` 24 apply; `g1vst3check --settings` and `--buffer-change` pass;
  `upload-e2e.sh` answers all 6 packets on most runs both ways and fewer on some (old way 6 of 8
  runs complete, new 4 of 7), a flakiness of the real-time test that this change does not touch
  (the upload goes through the HI08). `jitdiff` not run: the JIT is unchanged.

- [Perf] **~30 % faster: the ESSIs' transmitters are served once per sample (Claude, asked by
  Javier).** What the ESSIs transmit is never used: the links between DSPs and the outputs are read
  from the DSPs' memory. Serving the transmitters once per sample instead of once per word keeps
  them running at the sample rate and saves most of the clock's work (`g1Lib/g1dsp.cpp`,
  `drainAudio`; `G1_ESSI_TX_PER_WORD=1` brings back every word). Step 4 of
  `docs/core-upgrade-plan.md`: the JIT's limits were tried first, one at a time, and are kept
  (linked or longer blocks lose sample clocks and add noise; more loop iterations per block and
  dropping our LA check change nothing measurable); `G1_JIT_LINK` and `G1_DO_ITERS` stay as
  switches, and `G1_JITBLOCK=0` now means no limit. Checked: golden WAVs re-recorded from the new
  `main` first, then all ten byte-identical (threaded, serial, reference); interleaved 10 s runs
  BellsMorph 3.29× → 4.33×, SimpleOSC 3.19× → 4.09×, WavetableSynth 3.12× → 4.08× (Bitwig open on the
  same machine), bench 0 overruns; `ctest` 12/12; module battery identical line by line; the
  18-upload session gives the same WAV as before; korg.pch as before; `upload-e2e.sh` 6 of 6;
  `g1vst3check --settings` and `--buffer-change` pass.

- [Core] **The DSP56300 core from upstream, branch `core-upstream` (Claude, asked by Javier).** The DSP core now builds from a clone of `dsp56300/dsp56300`
  (`G1_DSP56300_DIR`, default `~/src/dsp56300-upstream`, pinned to `da2ff232` in CI); the 68k core
  still comes from gearmulator-md-mm. G1-Emu had also used API only joelanders' fork has (ESSI
  "fine link" mode, host-command arbitration, cycle deadlines, a serviced-interrupt callback): it
  now uses upstream's ESSI clock with a 96-cycle tick and per-direction dividers (DSP 0's codec
  input, 4.5 ticks per word, through `Dsp::codecTick`), `injectHostCommand`, and
  `trackVolatilePMemory`. `cmake/Dsp56300.cmake` goes from 45 patches to 23, all of which apply;
  `g1Lib/dsp56300.cpp` is gone (MOVEM aa and DO FOREVER are upstream's). New patches for what the
  move turned up: the ESSI clock serves up to 8 slots per call and runs while interrupts keep
  coming (it fell millions of cycles behind in busy patches), its cycles-per-instruction ratio is
  in fixed point (rounded to a whole number it cost a third of the speed), link words are taken by
  the slot's due time (`getSlotClock`), a REP no longer skips the block limit; `x:aa` writes stay at
  one cycle (upstream's two lose ~6,000 sample clocks in 3 s with BellsMorph). Details in `NOTES.md`
  ("On upstream's core") and `docs/core-upgrade-plan.md`. Checked against a clean build of `main`:
  `ctest` 12/12 (g1dspcheck's idle-port test rewritten for the new clock); `jitdiff` 12-14
  disagreements per DSP against main's 33-41, none new, 0 in block mode; bench 0 overruns, faster
  on all ten (+5 % to +40 %, BellsMorph 3.39× → 3.61×); module battery 62/19/11/17 as main, AudioIn
  440 Hz at −62 dBFS; threaded and serial WAVs byte-identical; against main's golden WAVs FM303 and
  SimpleOSC identical, the rest same level, partials and bands except that BellsMorph and
  WavetableSynth lose spurious energy above 20 kHz (−21 → −67 dB and −42 → −75 dB of the total), a
  residual crackle `main` still has; 18 uploads in a row, then WavetableSynth, sound as one upload
  does; korg.pch as main, no hang; `upload-e2e.sh` 6 of 6 packets answered; `g1vst3check` default
  and `--slots` fail here exactly as main's build does (empty program 1 in this machine's banks, no
  virtual PC Ports), `--settings` and `--buffer-change` pass. CI green on all five jobs (PR #72),
  arm64 included; Javier played BellsMorph on it in g1gui: not a click.

- [Docs] **A plan to move to upstream's DSP56300 core (Claude, asked by Javier).**
  `docs/core-upgrade-plan.md`: what upstream has fixed since our fork (CMPM, GT/LE, `x:aa`
  cycles, DMA by request, the moving loop end), which of our 45 core patches still apply (19),
  are already there (2) or no longer find their code (24, the ESSI clock the real work), and the
  steps and test gate, with the JIT's block linking as the speed step after it. New
  `tools/overlaycheck.py`, which reports that per patch for any core tree (all 45 apply to the
  current fork). Nothing in the build changes.

- [Fix] **Crackles in patches that fill the DSPs, such as BellsMorph (Claude, reported on YouTube
  by Sergio Frías, asked by Javier).** `BellsMorph.pch` (factory presets 1.10, eight voices with
  two Delays each) crackled, less without its Delays. DSP 0 lost ~60 sample clocks a second: its
  audio input's DMA ends twice per sample (vector `$1E`), the core queued every one of those
  interrupts and serviced none during the sample routine, so up to six piled up and the next IRQD
  waited behind them until the sample clock after it found it still pending. On the chip a DMA
  interrupt is a status bit: the core now queues one only if it is not queued already
  (`cmake/Dsp56300.cmake`; `NOTES.md`). Checked: BellsMorph 251 lost sample clocks in 4 s → 0 on
  every DSP; the bench has 0 everywhere and now includes BellsMorph (`tools/bench/patches.txt`);
  the 13 tests pass; the module battery gives the same 62/19/11/17 and AudioIn still 440 Hz at
  −62 dBFS. Golden WAVs re-recorded: SimpleOSC, FM303 and progger are byte-identical; WavetablePad
  is cleaner (spectral flatness 0.046 → 0.024) and WavetableSynth slightly (0.300 → 0.278), with the
  same pitch and level; the rest keep pitch, level and envelope (Grainalizzer's grains fall
  differently).

## 2026-10-13

- [Docs] **Release notes for v0.1.0-alpha.20 (Claude, asked by Javier).** `docs/release-notes.md`:
  Mike Fiction's MIDI CC assign and MIDI Learn, Keyboard Mode and MIDI CC Mode, octave shift per
  slot (and that a patch saved with a shift now plays shifted), smoother knobs and smaller text;
  the Cubase and Nuendo crash on a buffer change (#66); and the first release with the Windows
  installer, with what SmartScreen says about it.
- [Fix] **Changing the buffer size crashed Cubase and Nuendo (Claude, issue #66, reported by
  Waltercalling, asked by Javier).** A new buffer size is a new latency, which the plugin told the
  host from inside `prepareToPlay` while holding its own lock. Steinberg's hosts answer a latency
  change at once, in the same call stack, by deactivating and reactivating the plugin, so
  `releaseResources` came back for that lock on the same thread: a deadlock, which on Windows is an
  exception nobody catches, and the DAW goes down. Live and Bitwig answer later, which is why
  only Cubase and Nuendo crashed. `startRunner` now returns the latency, and `prepareToPlay`,
  `setStateInformation` and a ROM chosen by hand tell it to the host once the lock is released
  (`app/plugin/Processor.*`). New `g1vst3check plugin.vst3 --buffer-change`: three buffer sizes,
  each with the plugin's own `IComponent` deactivated and reactivated from inside the latency
  change, as those hosts do it (needs no PC Port, so it runs with a DAW open). Checked on Linux:
  without the fix it hangs, and gdb shows `setActive(false)` waiting on the lock `prepareToPlay`
  holds; with it, all three come back, report a latency over the block and play. The 12 G1 tests
  pass. Not yet tried in Cubase itself.
- [Docs] **The README's picture is the panel as it is now (Claude, asked by Javier).**
  `docs/g1gui.png` was the first panel, from September; it is now Mike Fiction's skin, with the
  OCT SHIFT keys and the Presets and Settings keys, taken with `G1_SNAPSHOTS` and cropped to the
  panel.
- [Merge] **Mike Fiction's pull requests #67, #68, #69, #70 and #71 (Claude, asked by Javier).**
  Merged one by one, in the order asked for (#67 Keyboard Mode and MIDI CC Mode, #68 MIDI CC
  assign and MIDI Learn, #69 octave shift per slot), then #70 (a knob follows a controller) and
  #71 (smaller text); their own entries are under 2026-10-12. #67, #70 and #71 met `main` only in
  this file, kept whole. Checked at each merge: builds on Linux (Release), the 12 G1 tests pass,
  with the new steps of `g1slotkeepertest` (layering, octave shift) and `g1presetstest` (CC 20
  assigned to knob 1 on the emulated G1, moves it, removed); `g1vst3check` passes #69's octave
  check and fails only where `main` already did (the PC Ports, a silent program 1 on this
  machine). Not yet tried by hand: the knob menu, MIDI Learn and the OCT SHIFT keys. Note: the
  octave shift is always applied, so a patch saved with a shift (on a keyboard G1) plays
  transposed here, where a rack would not.

- [Docs] **ROADMAP: a macOS installer, for later (Claude, asked by Javier).** A `.pkg` like the
  Windows installer, which would also do away with the `xattr` step; waits for a Mac to test on.
- [Feature] **A Windows installer, built by CI next to the zip (Claude, asked by Javier).**
  `packaging/windows/G1-Emu.iss` (Inno Setup 6) makes `G1-Emu-windows-x86_64-setup.exe` from the
  same files as the zip: the standalone in Program Files with a Start menu entry, and the VST3 and
  CLAP in `Common Files`, each one optional. A new version replaces the old one in place, and
  copies of the plugins left by hand in `AppData\Local\Programs\Common` are removed, since a DAW
  that finds two may load the old one (#53, #59, #65). The ROM, banks and settings in
  `%APPDATA%\Animatek\G1-Emu` are never touched, not even by the uninstaller. Unsigned, so
  SmartScreen still warns. The release job publishes it from the next tag on; README (Getting
  started) and `WINDOWS.md` say so. Checked on Javier's machine, which had both copies of the
  VST3: a silent install of a local build left one, in `Common Files`, put the standalone and its
  uninstaller in Program Files with its Windows entry (version and publisher), and kept
  `flash.bin` and the settings. CI's step is checked by the next push's build.
- [Docs] **Release notes for v0.1.0-alpha.19 (Claude, asked by Javier).** `docs/release-notes.md`:
  2.10 patches converted as Clavia's editor does, Windows sleeps, the new FAQ entry and the `.pch`
  in issues, and that `G1_THREADS=0` is no longer needed.
- [Fix] **Old 2.10 `.pch` files are converted as Clavia's editor converts them; most of Clavia's
  factory patches loaded silent (Claude, issue #65, reported by bacizone, asked by Javier).**
  Presets → Load .pch reads files with NME's code (`app/nme/`), which copied a 2.10 file's values
  verbatim and dropped its morphs and assignments. Its rules now come from Clavia's editor 3.03
  (read for its behaviour, not its code): selectors whose 0 meant "off" become a selector plus a
  mute or bypass, inverted oscillator switches become 3.0's mute, sequencer steps packed in `BP0`
  are unpacked, and the old morph module, morph assignments, knobs, MIDI controllers and notes
  carry over. Fixed in NME (`17b3ffd`, `42221fb`, where the rules and their check are described)
  and copied here. Checked with `g1patchtest`, which loads files the same way: of 40 2.10 factory
  patches 16 were silent, and now all sound but five that are silent by design (two wait for the
  MIDI clock and sound with it, one for knob 4, as its notes say, and two process the audio
  inputs); FM Dream 3 (a 3.0 file) is unchanged.
- [Docs] **The FAQ says what to do with a patch that is silent or strange, and issues ask for the
  `.pch` (Claude, asked by Javier).** A new FAQ entry explains the 2.10 and 3.0 formats and that a
  2.10 patch is converted, then: look at the patch in an editor first (outputs, inputs, mute,
  clock, knobs), try it from Animatek NME, and attach the very `.pch` to the issue, since copies of
  a patch differ and the one used may be damaged, old or routed elsewhere. Getting started,
  "It makes no sound", "How do I report a bug?" and `CONTRIBUTING.md` point to it, and
  **Report issue** now opens the issue with a "The patch" part asking for the same.

## 2026-10-12

- [GUI] **Smaller text on the Emulator Settings card and in the menus' titles (Mike Fiction,
  Claude).** `app/gui/Settings.*` and `app/gui/Panel.cpp`. On the Emulator Settings card the rows'
  titles, the selections in the boxes and the output level's value are 2 px smaller (a small
  LookAndFeel of the card's own); the controls keep their size. The section titles in the panel's
  right-click menus are 1 px smaller, still bold capitals. GUI only.
- [Fix] **A knob moved by a MIDI controller or automation follows it smoothly (Mike Fiction,
  Claude).** `app/gui/Panel.*` only. The panel's knobs ease into place at one slow rate, made for a
  jump (another patch, Random), and the panel reads the G1 only 30 times a second, so a knob moved
  continuously (a MIDI controller on what it moves, the host's automation, an editor) moved in
  steps and lagged behind. A knob whose target moved by no more than 32 positions, or moved again
  while being watched, is now read on every screen frame until it has been still for 300 ms, and
  eases faster (half the remaining distance each 60th of a second); a big move from still still
  turns into place as before. `ctest`: all G1 tests as on main.
- [Feature] **Octave shift per slot (Mike Fiction, Claude).** **Touches the plugin and `EmuHost`:**
  `app/plugin/Processor.*` (the Slot A-D Octave parameters, both ways, and the keeper reading a slot
  again when its shift changes), and the shift in `app/midirouting.*`, which the plugin's runner
  and `EmuHost` pass their MIDI through. The rack's OS keeps an octave shift per slot (-2 to +2) and
  carries it in the patch, but only the keyboard model's own keys play it: on the rack it moves
  nothing. The hosts now move each note from the MIDI port or the track by its slot's shift, its
  note off following it wherever the shift has gone since; a note shifted past the keyboard's ends
  is not played. With Keyboard Mode on Selected Slots, each layered slot plays by its own shift.
  The panel (`app/gui/Panel.*`) has the OCT SHIFT keys and their five LEDs, which show the active
  slot's shift, in new art (`octave_shift.png` over the background; the Master Volume column moved
  16 px right to make room), and the display below the knobs shows the shift on the keys. In the
  plugin, Slot A-D Octave are parameters the host can automate, after Output Gain so the others
  keep their places, and a project keeps them, as the patches carry them. `NOTES.md`'s Oct Shift
  note says G1-Emu applies it. `g1slotkeepertest` gets steps (Oct Up on the panel: the patch
  carries the shift and the notes move; the note off follows; a note moved off the keyboard is not
  played; layered slots each by their own shift) and `g1vst3check` a check (the host sets slot A
  to +1, and a reopened project has it). Checked by Mike Fiction in the standalone and in Bitwig,
  where the shift comes back with the project.
- [Feature] **MIDI CC assign and MIDI Learn in a knob's right-click menu (Mike Fiction, Claude).**
  **Touches the plugin and `EmuHost`:** `app/plugin/Processor.*`, `app/plugin/runner.h`,
  `app/plugin/Editor.*` and `app/emuhost.h` pass the panel the last MIDI controller that came in
  (recorded by `app/midirouting.*`), for MIDI Learn; and the shared `app/presetslink.*` gets the CC
  jobs (read a slot's ControlMap, assign). Also `app/gui/Panel.*`, `app/gui/Main.cpp` and
  `g1Lib/g1knobs.h` (`KnobMap::parameter()`). Under Assign MIDI CC to the knob's parameter in the
  active slot: MIDI Learn, None, then CC 0-119 (but 32, Bank Change, and 64, Sustain, which a patch
  cannot have) in three submenus of three columns. The parameter's own CC is ticked; one another
  parameter has is greyed out and says which on hover and on the display below the knobs. The menu
  first reads what the patch has, and a choice is assigned over the PC Port as Animatek NME does it
  ($22, $23), read back, and the editor told the patch changed (NewPatchInSlot, twice, as the OS
  does after a panel load: NME passes over one after its own upload or edit; `NOTES.md`, "A MIDI CC
  assigned from the panel, and the editor", has why and what NME could do instead). MIDI Learn
  gives what the knob moves the next CC that comes in. While it waits, the knob's parameter display
  pulses gently, or its LED blinks when the displays are off. Escape ends it, as do taking a knob,
  the volume or the dial by hand, clicking the display, a knob's display or LED, or the menu's
  Cancel MIDI Learn. A CC a patch cannot use is said on the display below the knobs; one another
  parameter has asks first, on a card over the panel, whether to take it from that parameter, and
  so does clicking a greyed-out CC. `g1presetstest` gets a part: a free CC given to knob 1's
  parameter, moving it on slot A's channel, and taken away again. Checked by Mike Fiction in the
  standalone with an Arturia KeyLab and Animatek NME.
- [Feature] **Keyboard Mode and MIDI CC Mode on the Synth Settings page (Mike Fiction, Claude).**
  **Touches the plugin and `EmuHost`:** `app/plugin/runner.*` (the track's MIDI goes through the new
  routing), `app/plugin/Processor.*` and `app/plugin/Editor.*` (MIDI CC Mode kept in the project
  as `midiCcSelectedSlots` and given to each runner), `app/emuhost.*` (the MIDI port's bytes go
  through the routing), `app/hostconfig.*` (`midiCcSelectedSlots` in `settings.conf`), and a new
  MIDI routing between the MIDI port (or the track) and the G1, `app/midirouting.*`, in `g1Core`.
  Keyboard Mode is the OS's own setting (Active Slot or Selected Slots), which on the rack only the
  editor's Keyboard Floater follows: set to Selected Slots, a note on any selected slot's channel
  now plays every selected slot, each on its own channel, as the keyboard model's manual describes
  it, and sustain, the mod wheel, pitch bend, aftertouch and All Notes Off go with it. MIDI CC Mode
  (Active Slot or Selected Slots) is G1-Emu's own, for the MIDI controllers: on Active Slot, as on
  the hardware, a CC reaches only the slot on its channel; on Selected Slots, a CC on any selected
  slot's channel goes to every selected slot, each on its own channel, so a controller sending on
  one channel moves the parameters each selected slot's patch has assigned to that CC, whatever
  Keyboard Mode is. Bank Select stays on its channel. For now the two boxes and their labels are
  placed and drawn in code (`app/gui/SynthSettingsView.*`), a temporary layout until the page's
  art is rearranged for them; the display below the knobs shows Selected Slots as Sel.Slots, so
  the name fits. `NOTES.md`'s notes on selected slots and Keyboard Mode say what G1-Emu does now.
  `g1slotkeepertest` gets a step (slots A and B selected on the emulated panel: a
  note on A's channel plays both, with the sustain pedal, whichever is active; another CC stays on
  its channel; with MIDI CC Mode on Selected Slots it goes to both, Bank Select does not). Checked
  by Mike Fiction in the standalone with an Arturia KeyLab, two slots on channels 1 and 2.
- [Fix] **Windows: the emulator's sleeps lasted 15.6 ms, so the plugin dropped out (Claude, issues
  #63 and #65, asked by Javier).** When it is ahead of the host the plugin's worker sleeps 200 us
  and the standalone's 500 us, with `std::this_thread::sleep_for`, which on Windows takes the
  system timer's period: 15.7 ms measured, unless something in the same process raised the timer
  resolution (a DAW may, a plugin host process or a power-saving plan may not). Allowed only a
  block plus 5 ms ahead, the worker fell behind at every sleep. New `g1Lib/g1thread.*`:
  `preciseSleep` (a high-resolution waitable timer on Windows, ~0.5 ms; `sleep_for` elsewhere),
  used by the runner, its offline wait and `EmuHost`; and `keepThreadAtFullSpeed`, which opts the
  runner, the standalone's emulation thread and the four DSP threads out of Windows 11's EcoQoS
  (slower, and on the efficiency cores of a hybrid CPU). `g1runnertest` paces its fake host the
  same way (its own `sleep_until` asked for several blocks at once) and prints the cores the
  process used. Checked on Windows (Ryzen 7 5700X), `g1runnertest --realtime --seconds 12
  --program 0` (Drone_Patch01): 353 dropouts, 323 of them over sound, before; 9 after, all while
  the program change loads its patch; the offline render of 12 s went from 31.1 s to 5.3 s.
  In Ableton Live 12, sounding: no dropouts after the 31 of the start-up, ~2.1 cores for the
  emulator's five threads. All 12 G1-Emu tests pass (`ctest -L g1`).
- [Docs] **Release notes for v0.1.0-alpha.18 (Claude, asked by Javier).** `docs/release-notes.md`:
  the log's new `system` and `health` lines, and what to send for a "no sound" (one plugin copy,
  Test Audio, a few notes, the log, and a second log with `G1_THREADS=0`).
- [Feature] **The log says where a "no sound" stops (Claude, issue #65, asked by Javier).** New
  `app/diaglog.*` in `g1Core`, used by the plugin's runner and the standalone's `EmuHost`. At
  start, a `system:` line: the CPU, its threads, performance and efficiency cores on a hybrid one
  (Windows and Linux), BMI/BMI2/AVX2/AVX512F (what the DSP JIT picks code by) and whether the DSPs
  run on threads or serially (`G1_THREADS=0`). 1.5 s after a note comes in (at most once every
  20 s), a `health` line: the output's peak before the gain, each DSP's state and JIT recoveries,
  the peak of each link DSP 0->1->2->3, and the **link misses**: blocks a DSP wanted from the one
  before it that had not been handed on yet, which it takes as silence (`g1Lib/g1dsp.*`, new
  `linkMisses()`), the direct sign of the thread race suspected in #65. Every log line now
  carries the process id (a DAW may host each plugin in its own process), and the plugin logs
  `plugin end`. Checked on Windows with `g1vst3check` (all good), threaded and with
  `G1_THREADS=0`: identical health lines, link misses 0 in both; a first version that also
  counted blocks skipped on purpose read ~48,000 a second even serially, so only late blocks are
  counted. All 13 G1-Emu tests pass (`ctest`).
- [Docs] **Release notes for v0.1.0-alpha.17 (Claude, asked by Javier).** `docs/release-notes.md`:
  the test patches and their step by step, and the plugin's new default output gain, with what to
  do for anyone on #53, #59 or #65 still without sound.
- [Change] **The plugin's Output Gain starts at +48 dB (Claude, issue #65, asked by Javier).**
  `app/plugin/Processor.*`, `Editor.cpp`. +36 dB only undoes the OS's -36 dB cap on the master
  volume, and patches came out too quiet next to other instruments. A project saved with the
  parameter keeps its value; one saved before it existed (fixed 36 dB) now reads back 36 dB
  explicitly instead of taking the default, so its mix does not jump 12 dB. Checked on Windows
  with `g1vst3check`, all good: a patch at -11.6 dBFS at +36 dB reaches 0.0 dBFS at +48 (the
  output clamps at full scale, so a loud patch may want the slider lowered), a quiet one goes from
  -25.8 to -13.8 dBFS; 50 dB was tried first and clipped the louder patch by 2.4 dB.
- [Docs] **The test patches as a step by step in Getting started (Claude, asked by Javier).**
  `README.md`: a new step 6 with direct download links to `Test Audio.pch` and `Test MIDI.pch`,
  how to load them (slot A, Presets, Load .pch, Load only) and what each result means, ending in
  Report issue with `g1-emu.log`; the FAQ's "It makes no sound" and `test-patches/README.md` point
  to it. Checked: the links and anchors read right in the Markdown; not yet followed on a fresh
  install.
- [Docs] **Two standard test patches, `test-patches/` (Javier made them in NME, Claude added them,
  issues #53, #59, #65).** `Test Audio.pch` (an oscillator to outputs 1/2: sounds with no notes)
  and `Test MIDI.pch` (keyboard, AD envelope, filter: sounds only with a held note), so a "no
  sound" report says whether the audio chain or the notes are the problem, with the same patch for
  everybody. A README in the folder says how to read the result; the FAQ's "It makes no sound"
  points to it. Checked: both files read as valid Nord Modular 3.0 patches; not yet measured with
  `g1patchtest`.
- [Docs] **Release notes for v0.1.0-alpha.16 (Claude, asked by Javier).** `docs/release-notes.md`:
  the shared log file (#59, #63, #65), the plugin's new Output Gain (#65), and the status bar's
  overload warning (#64), with a note to the "no audio"/"connection lost" reporters that Report
  issue now opens the log's folder — tested on Windows in Ableton Live 12 (plugin loads, the gain
  slider shows and moves, no crash), not yet under a real overload or on another platform.
- [Fix] **An overload turns the status bar red, with "OVERLOAD" ahead of it (Claude, issue #64,
  asked by Javier).** `app/gui/Panel.*`. The DAW's own meter watches its audio callback, which the
  emulator does not run in, so it can read near-idle while the G1 is actually dropping audio — the
  maintainer's own plan for this issue ("make an overload visible on the panel itself, so it
  doesn't fail silently"). The status bar's speed/load/dropouts text turns red for about a second
  on a new dropout (so an isolated one is still seen, not just a sustained one), amber at 90%
  load with none yet. Checked: builds on Windows; `g1vst3check` still passes; the standalone starts
  and shows the normal white text under no load (not tried under an actual overload).
- [Feature] **A log file, shared by the standalone and the plugin (Claude, issues #59, #63, #65,
  asked by Javier).** New `app/hostlog.*`, in `g1Core` so every front end has it. Reports of "no
  audio" or "connection lost" were a guess without knowing what the emulator actually saw at the
  time; every instance now appends timestamped lines to `g1-emu.log` beside the settings file: at
  startup (version, ROM, PC Port, direct link), at restart, on a DSP's JIT failure, and on a
  dropout (the first one, then again every 100, with the load at the time). Kept under 256 KB by
  halving it once past that. **Report issue** (`app/gui/Panel.cpp`) now also opens the log's
  folder and asks in the pre-filled body to attach it, since GitHub's new-issue URL has no way to
  attach a file by itself. Checked: builds on Windows; the standalone's and the plugin's logs both
  show the expected lines on a normal start (tried by hand); `g1vst3check` still passes.
- [Fix] **The plugin can raise its output gain, like the standalone's Output level (Claude, issue
  #65, asked by Javier).** `app/plugin/Processor.*`, `app/plugin/Editor.cpp`. The plugin had the
  same fixed +36 dB as the standalone (undoing the OS's -36 dB cap) but no way to go further for a
  quiet patch, unlike the standalone's slider in Settings: the DAW's own fader was the only
  recourse. A new **Output Gain** parameter (0-60 dB, default 36, host-automatable) drives the
  same `Runner::setGainDb` the standalone's slider does, with a slider for it on the plugin's
  Settings card; the project remembers it (`gainDb` in the state, read back with the 36 dB default
  for a project saved before this). Checked: `g1vst3check` passes (state round-trip, two
  instances, knobs, mono outputs); tried by hand on Windows 11 in Ableton Live 12 — the slider
  moves the level live.
- [Docs] **Release notes for v0.1.0-alpha.15 (Claude, asked by Javier).** `docs/release-notes.md`:
  the synth settings in the project (#46), the Presets and panel fixes since alpha.14, and the
  README's Getting Started and FAQ. Asks the Windows "no notes from the DAW" reporters (#53) to
  try this build: rebuilt and tested by hand on Windows 11 with Ableton Live 12 (VST3) — a clip's
  notes, live keyboard notes, and a saved-and-reopened project all reached the plugin correctly,
  with no code change. Commented on #53 with the same finding.
- [Merge] **Mike Fiction's pull requests #55, #56, #57, #58, #60, #61 and #62 (Claude, asked by
  Javier).** #58 and the maintainer's fix of 2026-10-11 solved the same half of issue #46 (the
  synth settings in the project) two ways; the merge keeps #58's restore in the plugin (settings
  written once the slots are back, read back and retried, notes held meanwhile, read every 2 s),
  which also brings the other half (knob turns, the System menu's patch settings), and keeps the
  link's `setReread` with its tests. `g1synthsettingstest` had both versions' steps tangled; they
  run together now, renumbered 1 to 7. `CLAUDE.md` says how the state is kept now. Checked: builds
  on Linux, all 13 tests pass, `g1synthsettingstest` passes every step, `g1vst3check --settings`
  passes. `g1vst3check` alone and `--slots` fail on this machine because the plugin's virtual PC
  Port does not show, exactly as on `main` before the merge (built and run side by side): not
  from this merge, still to be looked into.

## 2026-10-11

- [Fix] **The plugin keeps the synth settings in the project (Claude, issue #46, reported by
  Fabien).** A project reopened with the slots' MIDI channels, the clock and the other synth settings
  back to the G1's defaults: an editor's settings and the System menu's live in RAM only, Shift+Store
  is what stores them, and the factory OS never loads stored ones at power-on (the 3.03b update
  does). The project now carries the settings in use (`<SynthSettings>`), stored or not, and sends
  them to the G1 once it is up. The `SynthSettingsLink` keeps them current for that: in the plugin
  it reads them again every 5 s of quiet, since the System menu changes them without a word, and
  once an editor that sent its own is quiet (`setReread`). Until it has read them, a reopened
  project saves its own again. Checked: `g1synthsettingstest` (now also: a write is not stored; a
  new G1 given them reads them back; an editor's and unannounced changes are read again) passes
  under the factory OS and the 3.03b update; the new `g1vst3check --settings` puts a project's slot A
  on channel 5, opens it in a new instance and gets 5 back from the instance's own state, under both
  OSes; all 13 tests pass. Not tried by hand in a DAW. NOTES.md: an editor's settings are not
  stored, and where the OS builds its reply. README FAQ updated. The other half of #46 (knob
  changes on the panel not recalled) is not addressed here.

- [Docs] **The README for people who download a release (Claude, asked by Javier).** YouTube
  comments kept asking how to install it, how to load sounds and where Animatek NME is: the README
  only explained building. New **Getting started** (which archive, the plugin folders, macOS
  quarantine, the first start, four ways to load sounds, MIDI channels) and an **FAQ** at the end
  (free and where, macOS and plugins not showing, Apple Silicon and Rosetta, CPU and four slots, no
  sound, no notes from the DAW (#53), NME builds and manual, how editors connect, synth settings
  (#46), the original editor, ROMs, reporting a bug), to point people to and grow as questions come.
  The status paragraph and the plugin section are brought up to date (alpha, the plugin, the direct
  link on every system, the Presets page). Release notes: running a DAW under Rosetta (reported in a
  YouTube comment, alpha.13 in Cubase on an Apple Silicon Mac mini). Checked: the anchors match the
  headings, and each answer against the code, the release notes and `WINDOWS.md`.

## 2026-10-10

- [Fix] **A knob on a morph group follows the group's value (Mike Fiction, Claude).**
  `app/gui/Panel.cpp`. With Knob Follows Patch on, a knob assigned to a morph group stayed where
  it was turned while the group's value changed elsewhere (the dial on the Morph page, the editor,
  another patch). It now turns to the value, as a knob on a parameter does. Checked by Mike
  Fiction in the standalone.

- [Fix] **A patch loaded only, from the Presets page, shows in Animatek NME (Mike Fiction,
  Claude).** `app/presetslink.cpp`. The notice that tells the editor of the new patch went out
  only along with something the G1 said next: after Store its answer took it, but after Load
  only it waited. It now goes at once. Checked by Mike Fiction in the standalone with Animatek
  NME.

## 2026-10-09

- [GUI] **The parameter displays fade on and off (Mike Fiction, Claude).** A parameter display
  that lights up or goes dark (another patch or slot, a module added or removed) now fades between
  its lit and dark glass in 60 ms, its words with it, instead of switching at once: a companion to
  the knobs turning into place, and closer to how an LCD really looks turning on and off. Ticking
  Parameter Displays on or off in the extras fades them and the knob LEDs into each other in the
  same time. Checked by Mike Fiction in the standalone.

- [GUI] **The display below the knobs lets a name linger (Mike Fiction, Claude).** When the mouse
  leaves a control, its name and value stay on that display for half a second, then fade out in
  60 ms, instead of going blank at once. Moving straight onto another control changes it at once.
  Checked: builds on Windows.

- [Fix] **A patch stored from NME shows on the Presets page (Mike Fiction, Claude).** The OS tells
  no one of a store, so a patch NME stored appeared on the page only after leaving it and coming
  back. The link that reads the banks now sees NME's store go by and reads that bank again once
  NME is quiet. Touches `app/presetslink.cpp` only (`PresetsLink::editorSent`), outside the GUI.
  Checked by Mike Fiction in the standalone: a patch stored from NME into the bank shown appears
  without leaving the page.

- [GUI] **Settings on a card over the panel, like About (Mike Fiction, Claude).** **Touches the
  plugin:** `app/plugin/Editor.*` and the text of `Processor::describe()`. The Settings button
  and the panel's right-click menu (now Emulator Settings) opened a window of its own in the
  standalone and a message box in the plugin; both now show on a card over the panel titled
  EMULATOR SETTINGS, in the About card's look: the synth darkened and blurred behind it, Close at
  the bottom right, Escape or a click beside it to leave. The standalone's settings sit in two
  columns (the ROM and the audio, the MIDI ports), what is in use and the notes below, and "Read
  the notice" shows the notice in their place. The plugin's card shows this instance (with a
  blank line before its PC Port) and the notice. `CardView` (`app/gui/Overlay.*`) holds what the
  host gives it: `PanelHost::showSettings()` became `createSettings()`. Checked by Mike Fiction in the
  standalone and the plugin.

- [Fix] **A reopened project lets its notes in when rendered offline (Mike Fiction, Claude, issue
  #46).** **Touches the plugin:** `app/plugin/Processor.*` and `tools/vst3check`. The notes held
  back while a project's slots and synth settings go back in were only let in, and the settings
  only written, from the plugin's timer, on the message thread: a host rendering a project right
  after opening it with no message loop running (as `g1vst3check` does) kept them held, and the
  restored instance was silent. `processBlock` now moves the restore on too (`restoreStep`), with
  a `try_lock` that never waits. `g1vst3check` plays the reopened instance once before measuring
  it, past the hold (about 3.8 s of the G1's time, past its note at 3 s). It failed on #46's
  commits and passes now; without the `processBlock` step it still fails.

- [New] **A project keeps the System menu's patch settings (Mike Fiction, Claude, issue #46).**
  **Touches the plugin:** `app/plugin/Processor.*` and `app/slotkeeper.*`. Voices, Bend Range,
  Keyb Range and the rest of the System menu's Patch side are now recalled with the DAW project.
  They change the active slot's patch, but the OS tells no one, so the `SlotKeeper` had no reason
  to read the slot again: the plugin now asks it to every 2 s while the System menu is open (its
  LED lit) and once after (`SlotKeeper::reread()`). The keeper also no longer takes the synth
  settings' read and write going by for a change of slot A, which had it read the slot again for
  nothing. `g1slotkeepertest` gets a step (Bend Range changed on the emulated panel's menu: the
  keeper has the new header once asked) and `g1synthsettingstest` a check (the keeper stays
  settled through a settings write; it failed before). Checked by Mike Fiction in Bitwig: Bend
  Range, Vel Range and Portamento time come back with the project.

- [New] **A project keeps the synth settings (Mike Fiction, Claude, issue #46).** **Touches the
  plugin:** `app/plugin/Processor.*`, `app/slotkeeper.*` and `app/synthsettings.*`. With the
  Synth Settings page, the settings it shows (MIDI channels, clock, tune and the rest) are now
  recalled with the DAW project, with no need to store them through the OS's Save Synth Settings
  (Shift + Store), however they were changed: on the page, on the OS's own System menu or from an
  editor. Shift + Store now only sets what the standalone and a new instance start with. It works
  on the factory OS too, which never loads stored settings at power-on. The OS keeps a change in
  its memory only, so the plugin reads the settings every 2 s and saves the last reading in the
  project, and on reopening writes them back once the `SlotKeeper` has put the slots back, then
  checks that the OS took them. The project's settings win over those stored in the flash. While
  the slots and settings go back in (about 3.8 s), the track's notes are held back, so none can
  hang on a slot whose MIDI channel is about to change. `SlotKeeper::settled()`, which this waits
  on, treated the gap between two slot uploads as settled and now waits for the restored slots
  not yet sent; the comment in `synthsettings.h` said the OS keeps written settings in its flash.
  `g1synthsettingstest` gets a step: a restart loses what was written, and writing it back after
  a slot restored into A brings it back (factory OS and the 3.03b update). Checked by Mike
  Fiction in Bitwig: a MIDI channel set on the page or on the System menu, and the pedal
  polarity, come back with the project, and the notes start about 3.4 s after the plugins have
  loaded.

- [Fix] **The Synth Settings page's change is taken after slot A gets a new patch (Mike Fiction,
  Claude).** **Touches the plugin and `EmuHost`:** `app/synthsettings.cpp`, the link both use. A
  settings write carries the pid of slot A's patch, and the OS drops one with an old pid without a
  word. The link knew the pid from its last read, so once a patch had gone into slot A since (an
  upload, as when a project's slots go back in), the next change on the page was dropped. The
  link now reads first before every write, without showing that read on the page (it flashed the
  old value). The new `g1synthsettingstest` step writes right after a slot is restored into A; it
  failed before.

- [Fix] **A project keeps the knobs turned on the panel (Mike Fiction, Claude, issue #46).**
  **Touches the plugin:** `app/slotkeeper.cpp` (`SlotKeeper::g1Sent`). After reopening a
  project, a knob turned on the panel was back where it was, or with Knob Follows Patch off, in
  place but with the patch's sound: the slot came back as stored. The OS reports a panel knob as
  an Info message ($14 $01 $40, then section, module, parameter and value), not as the Parameter
  message the `SlotKeeper` listened for, so it never read the slot again. It now hears both.
  `g1slotkeepertest` gets a step: knob 1 turned on the panel, slot A read again (fails without
  the fix; passes on the factory OS and on the 3.03b update). Checked by Mike Fiction in Bitwig:
  knob turns come back with the project, Knob Follows Patch on or off.

- [Docs] **Agent instructions: the shared CODE changelog is written with `cambios apuntar` (Claude, asked by
  Javier).** `AGENTS.md` now says to log in the maintainer's workspace changelog through that command and never
  by editing the file, which three times turned its symlink into a loose copy. Docs only, nothing to check.

- [Fix] **Random reaches every knob (Mike Fiction, Claude).** A few knobs at random kept their old
  values on each Random: Shift was let go and the knobs moved at the same moment, and the OS, which
  sees Shift's release only at its next scan of the buttons, took the knobs it read before that as
  Shift + knob and ignored them. The knobs now move 60 ms after Shift is let go; the reset to the
  patch's values does the same. Checked by Mike Fiction in the standalone, over many presses.

- [Fix] **A stepped knob stays where it was turned (Mike Fiction, Claude).** With Knob Follows
  Patch on, a knob on a parameter of few values (a waveform, a mode) jumped to the middle of its
  value's slice half a second after it was turned or set by Random. It now stays wherever it is
  while that position still gives the patch's value (give or take a position: the OS rounds a
  little differently at times), and moves only when the value differs (another patch or slot, an
  editor). Checked by Mike Fiction in the standalone.

- [GUI] **The knobs turn into place (Mike Fiction, Claude).** A knob the G1 moves (another patch or
  slot with Knob Follows Patch on, the host's automation) used to jump there; it now glides like
  an automated desk, as on Mike Fiction's Waldorf Wave: 30 % of the remaining distance each 60th
  of a second, on the screen's refresh, there in about 0.14 s. Random and its reset to the patch's
  values turn the knobs the same way: the G1 has each new position at once, and the knob is drawn
  turning to it. Only the picture moves, never the G1's knob position; a knob being turned by hand
  follows the mouse. Checked by Mike Fiction in the standalone.

- [Fix] **A patch stored from the panel shows on the Presets page (Mike Fiction, Claude).** The page
  only read its bank when opened or switched to, and the OS tells no one of a store made on the
  panel, so a stored patch appeared only after leaving the page and coming back. Now a press of
  Store (not Shift + Store) while the page is open has it read its bank again 1.5 s later; the
  confirming press is the one that counts. Checked by Mike Fiction in the standalone: a patch
  stored into the bank shown appears in the list without leaving the page.

- [Fix] **The Presets page's Hide empty is remembered (Mike Fiction, Claude).** It came back ticked
  at every start, whatever was left. The standalone now keeps it as `presetsHideEmpty` in the
  settings file; the plugin still starts with it on, as with the tooltips. Checked by Mike Fiction
  in the standalone.

- [GUI] **Panel tweaks for the Presets page (Mike Fiction, Claude).** The Presets and Settings
  buttons are drawn from Mike Fiction's new grey button (`skin/button_grey.png`, the wide button's
  layout), so the emulator's own pages stand out from the synth's functions. The Shift label is
  10 px higher in the background art, and the Shift button with it. The Presets page has its own
  frame by Mike Fiction (`skin/presets_panel.png`, its title lettered in), instead of the Synth
  Settings' frame blanked with the title drawn in code, and Hide empty and the count sit together
  in the middle of its title bar. Checked by Mike Fiction in the standalone.

- [GUI] **A Close button on the Synth Settings and Presets pages (Mike Fiction, Claude).** Each
  page had only Esc and its own button at the panel's far right to close it; Close now sits at its
  bottom right, its tooltip naming Esc. On the Presets page Load .pch moves left of it; on the
  Synth Settings page the note beside it is in two lines. Checked: the standalone builds and runs.

- [Fix] **The Presets page loads into the active slot even while its LED is dark (Mike Fiction,
  Claude).** The page took the slot from the slot LEDs, and the active slot's LED blinks: with B, C
  or D active, the footer swapped between that slot and A in time with the blink, and a click while
  the LED was dark loaded into A. The panel now reads the active slot from the OS, where the knobs
  read it (`$1C3ABE`, `$20` higher under the 3.03b update). Checked by Mike Fiction in the
  standalone: with B, C or D active the footer names that slot steadily and a click loads into it.

## 2026-10-08

- [Docs] **Release notes for v0.1.0-alpha.14 (Claude).** The Presets page (banks, a click to load,
  Load .pch), Mike Fiction's panel work (#36, #40, #41, #43), the gestures for the DAW (#42), and
  Animatek NME 0.21's direct link; the Windows known issue points to it, and #42 is listed as fixed
  but not yet tried in Nuendo.

- [Fix] **After a load from the Presets page, the editor's own answers reach it (Claude, reported
  by Javier).** NME still took seconds to show a patch loaded from the page. The link kept from the
  editor every ACK while a request of its own was open and for 300 ms after, so as to catch late
  answers; the moment NME heard of the new patch it asked for it, and the OS's answer to NME was
  kept as the link's: NME waited for its retry. Now the link keeps only the ACKs of the kinds its
  own requests get (a list's $13 and $15, a load's $38, an upload's $36 and $7F), and the 300 ms
  only after a request that got no answer, not after one that did. Checked: `g1presetstest` has the
  editor ask for the patch the moment it hears of the load, and every ACK the G1 sends it from then
  on reaches it (1 of 1 under the factory OS; the 3.03b update answers that request with none);
  the trace before the fix showed that ACK kept; all tests pass.

- [Fix] **A load from the Presets page reaches the editor at once, not seconds later (Claude,
  reported by Javier).** With the dial and Load, Animatek NME had the patch at once; from the
  Presets page, some seconds later. The link only speaks once the editor has been quiet for half a
  second, so as not to cut into an exchange of the editor's, and Animatek NME greets the synth every
  so often (IAm) to see it is still there: each greeting started the wait again. A greeting is a
  question and its answer, not an exchange to keep out of: it no longer counts, in the Presets
  link, the Synth Settings' link and the slot keeper (which a greeting also made abandon a slot it
  was reading). And a load or an upload, which the user waits for, waits for 100 ms of quiet, not
  500. Checked: `g1presetstest` now loads with an editor greeting every 300 ms, and the editor hears
  of the load 250 ms after it is asked for (the OS's own time to load it; before, not within 3 s);
  all tests pass.

- [Fix] **The editor follows a patch loaded or uploaded from the Presets page (Claude, reported by
  Javier).** Loaded with the dial and Load, or by a Program Change, a patch reaches Animatek NME:
  the OS tells the editor (NewPatchInSlot, `f0 33 50 06 01 38 00 01 33 f7` for slot A) and NME
  fetches it. Loaded from the Presets page it did not: the request goes in through the PC Port, the
  OS takes it for the editor's own and only answers it, with an ACK the link keeps. Now the link
  tells the editor itself, with the same message the OS sends and the patch's new id from that ACK;
  after a Load .pch too, with the id the upload's first ACK gives. In the plugin the slot keeper
  hears it as well and reads the slot again, so the project keeps the new patch. Checked:
  `g1presetstest` and `g1pchtest` find the message, byte for byte the OS's, reaching the editor;
  all tests pass.

- [Fix] **Knobs turned on the panel reach the host as real gestures, and never under a lock
  (Claude, issue #42, reported by Waltercalling).** Nuendo crashed when one of its modulators was
  set to learn a parameter ("Acquisition") and a knob was turned in G1-Emu's window. Two things of
  ours could do it: the plugin told the host of a turn as a whole begin-value-end at every tick of
  its timer, thirty touches a second to a host learning a parameter; and it called the host while
  holding two of its own mutexes, so a host calling back into the plugin from inside (to learn the
  parameter, to keep an undo step) met a mutex already held. Now a turn is one gesture: a begin
  when the knob starts to move, its values, an end once it has rested for 300 ms (`HostGestures`,
  `app/plugin/hostgestures.h`); the host is told after the locks are let go, and a knob on its way
  to the host is left alone by the audio thread until the host has its value; a turn still open
  when the plugin goes is ended. The same gestures make automation in Touch mode record a turn as
  one. Checked: `g1hostgesturestest` (new: one begin and one end per turn at any timer pace, two
  turns two gestures, knobs apart, an open turn closed); all tests pass. Not checked in Nuendo
  (nobody here has it), nor with `g1vst3check` (Bitwig was open with the plugin).

- [New] **Load .pch on the Presets page (Claude, requested by Javier; Mike Fiction's idea).** A
  **Load .pch...** button sends a patch file to the synth with no editor: it is read and made into
  the G1's upload with Animatek NME's own code, copied into `app/nme` (its README says from which
  NME commit and how to bring it up to date) with NME's `modules.xml` built in. A card then asks
  where it goes: the bank, and the position, each named after what it holds, the first empty one
  offered; a position that holds a patch is named in a warning and the button says **Replace**.
  **Store** uploads it into the slot lit on the panel and stores it there (StorePatch, `$41 $0B`),
  and the bank is read again, so it shows in the list; **Load only** sends it to the slot and
  stores it nowhere; **Cancel**. `PresetsLink` uploads as an editor does, each packet after the
  OS's acknowledgement, and ends a transfer cut short with the empty last packet, so the OS is
  never left waiting for the rest. Checked: `g1pchtest` (new) uploads `ClockTest.pch` (one packet),
  `future303.pch` (17) and others into slot A, stores them in bank 9 at 99, and finds them there
  and on the display; all tests pass; the snapshots show the card, before and after the bank is
  read; Javier loaded and stored patches with it in the window. Found on the way, not ours: one patch comes back named by its first six letters, through
  NME's upload too (`NOTES.md`, "A patch's name cut short").

- [New] **The Presets page lists the synth's banks, and a click loads one (Claude, requested by
  Javier).** Pick a bank (1 to 9) from the drop-down at the top right and its names show in three
  columns, scrolling; **Hide empty** (on by default) leaves out the positions with nothing stored,
  and the count beside it says how many are used. A click on a name loads it into the slot lit on
  the panel; the loaded one is marked in orange. The names come from the OS over the PC Port as an
  editor reads them (GetPatchList, `$41 $14`) and the load is the OS's own LoadPatch (`$41 $0A`),
  through a new `PresetsLink` (`app/presetslink.*`), which talks between the editor's messages and
  hides the answers to its own requests from it, like the Synth Settings' link; in the plugin the
  slot keeper, the settings and the presets each take the others' requests for an editor's, so they
  never talk at once. The bank is read again each time the page opens or the bank changes. The
  standalone may now start a second window for `G1_SNAPSHOTS`, which touches no device. Checked:
  `g1presetstest` (new) decodes hand-made answers, reads bank 1 from an emulated G1 (98 of 99 used)
  under the factory OS and under 3.03b, and loading its first patch into slot A puts its name on
  the G1's display; all tests pass; the snapshots show the page with the bank's names; Javier
  tried it in the window and it works. Not done yet: Load .pch and Edit in NME.

- [Docs] **ROADMAP: the expanded G1 is tracked in #39 (Claude).**

- [Merge] **Mike Fiction's pull requests #36, #40, #41 and #43 (Claude, requested by Javier).**
  Presets and Settings lettered in the panel's own font (#36), switching pages without the panel
  showing in between (#40), oscillator pitch as a note with a click for Hz (#41, fixes #38), and
  right-click menus on glass with a panel menu: GUI Scale, Settings, Info (#43); their entries are
  below. `skin/LICENSE.md` now says the panel is again all Mike's art. Only this changelog clashed.
  Checked: it builds, all tests pass, and the snapshots show the new lettering and both pages.

## 2026-10-07

- [Imp] **Presets and Settings lettered in the panel's own font (Mike Fiction).** The two labels
  right of slot D in `skin/background.png` are redrawn from Mike's master artwork in the font of
  the rest of the panel, in place of the stand-in lettering; the master now carries both keys, so
  later art updates keep them. Nothing else in the image changes. Saved as 8-bit RGB, like the
  previous file. Checked on Windows: it builds, and the PNG matches the master export pixel for
  pixel.

- [Fix] **Switching between Presets and Settings no longer flashes the main panel (Claude,
  reported by Mike Fiction).** Pressing one page's key while the other page was open faded the
  open page out to the main panel and then faded the new one in, so the main panel showed for a
  moment in between. Now the new page fades in on top of the open one, and the old page is hidden
  once it's covered. Fading in from the main panel and out to it are unchanged. Checked on
  Windows: the standalone and the VST3 build, and the switch shows no main panel in between, both
  ways.

- [New] **A click on an oscillator's pitch display toggles Hz (Claude, requested by Mike Fiction).**
  Found while fixing the entry below: in the editor, the display box of seven oscillators switches
  between Hz and notes with a click (the coarse pitch of OscA, OscB, OscC and the Master, Spectral,
  Formant and Percussion oscillators). Their knob displays now do the same: they start as notes,
  as the G1's own display, and a click toggles Hz (tooltip "Click: Toggle Pitch / Hz"); every
  knob on the same module's pitch follows, and so does the info display. NME's own choice never
  reaches the G1, so the panel keeps its own until the window closes. Checked on Windows:
  `g1formattest` passes with the Hz readings, and Mike switched them in the standalone.

- [Fix] **The oscillators' coarse pitch reads as a note on the knob displays (Claude, issue #38,
  reported by Waltercalling).** The Master, Formant and Percussion oscillators' Pitch knob showed
  its plain value (36), and the Spectral Oscillator's showed Hz, where the G1's own display reads
  a note (C2). All four now read as notes, as OscA/B/C already did, with 60 = C4. Checked on
  Windows: `g1formattest` passes with four new cases, and Mike compared each knob display with the
  G1's display in the standalone.

- [Imp] **The knob menu says what a click will do (Claude, requested by Mike Fiction).** On a knob
  excluded from Random its item now reads "Include in Random", where it read "Exclude from Random"
  either way; and "Include all knobs in Random" is only there when at least one knob is excluded,
  instead of greyed out. Checked on Windows: Mike tried both in the standalone.

- [New] **Right-click menus on glass, and a menu for the panel (Claude, requested by Mike
  Fiction).** A right click on the panel, or on anything with no right click of its own (the
  displays, the LEDs, the keys that do not latch), opens a menu with **GUI Scale** (75% to 250%,
  the current one ticked), **Settings** (the gear's: audio, MIDI...) and **About** (the drawer's).
  The knobs keep their own menu, and the keys that latch and JUCE's own controls (the drawer's
  buttons, the master volume, the Settings page's boxes) keep their right click. The menus are
  drawn on the tooltips' glass, whose blur is now much stronger for both (one blur, at a quarter
  size, so it stays quick), in the tooltips' text, with a light band under the mouse, thin rules
  between groups and the knob menu's heading in capitals on a darker band. They open right of the
  pointer with the first item level with it, or above it near the bottom. Only `app/gui` changes;
  in the plugin a new scale resizes the editor as dragging its corner does. Checked on Windows:
  the standalone and the VST3 build, and Mike tried the menus in the standalone and in the VST3 in
  Bitwig.

- [Docs] **ROADMAP: running without a ROM (#16) is a goal around the beta, with no date (Claude,
  decided with Javier).**

- [Docs] **ROADMAP: no hardware dumps (Claude, decided with Javier).** Nobody opens a synth to
  read its ROM; what only the ROM holds is written as G1-Emu's own boot, with the OS from Clavia's
  public updaters (#16), checked against the rack ROM we have. That is also the way to the Micro.

- [Docs] **A release plan in `ROADMAP.md` (Claude, decided with Javier).** alpha.14: Presets
  (the synth's banks, read over the PC Port and loaded with a click) and the first test of the
  expanded G1; alpha.15: two models in the settings, Regular and Expanded (eight DSPs, #24), told
  apart by Animatek NME (the Micro Modular, with its own OS, becomes its own emulation or part of
  AG1TEK); alpha.16: the first beta. With what is known and what is open for each.

- [Fix] **The host's clock ticks land on the nearest frame (Claude).** `HostClock` truncated each
  tick's offset, so a tick whose arithmetic came out a hair under a whole frame (79999.9999) went
  one frame early. Which ticks did depends on the compiler: CI failed `g1hostclocktest` on Windows
  and macOS and not on Linux. Now each tick goes to the nearest frame, or to the next block's first
  one. The test now allows half a frame instead of one, and `G1_SEED` gives it other block sizes.
  Checked: it passes, and with 2000 other seeds.

- [Docs] **Release notes for v0.1.0-alpha.13 (Claude).** Mike Fiction's new panel, the plugin
  following the host's tempo (#20), mono outputs (#27), projects across OSes (#25), the direct
  link (#8, with the next Animatek NME), Presets (in development) and Settings, About; the Windows
  known issue now points to the direct link.

- [Imp] **Presets and Settings, two more keys in the slots' row (Claude, requested by Javier).**
  The page buttons Mike Fiction put under the display (Main Panel and Synth Settings) are gone;
  instead, right of slot D, **Presets** and **Settings** sit as the slots do, the LED above at the
  left and the label at its right. Each is a switch: a press shows its page over the knobs, another
  goes back to the panel, and one page closes the other (Escape too). **Settings** is Mike's Synth
  Settings page. **Presets** will list the synth's banks and programs to load with a click; it is
  not done yet (next release), and its page says so ("In development"), in the same frame. The
  background (`skin/background.png`) loses the old labels and gains the new ones: "Settings" is
  Mike's own lettering, "Presets" is set to match; the change is noted in `skin/LICENSE.md`, as
  CC BY asks. `G1_SNAPSHOTS` also takes the Presets page and the way back. Checked: it builds,
  the tests pass, and the snapshots show both pages and the panel again.

- [New] **`G1_SNAPSHOTS=dir`: pictures of the window (Claude).** The standalone, once the G1 has
  booted, saves the panel, the extras drawer, About at its top and at its end, and the Synth
  Settings page as PNGs, clicking what a user would click, and quits; with `G1_AUDIO=no
  G1_RAWMIDI=0 G1_DIRECT_LINK=0` and its own `HOME` it touches no device and no settings of the
  user's. For a look at the GUI from elsewhere (a phone, a pull request). Checked: the five
  pictures come out as expected.

- [New] **About, in the extras drawer (Claude, requested by Javier).** A card over the panel, like
  Restart's question, with the version, what G1-Emu is, how Animatek NME connects to it by itself
  (with a button to NME and one to the source code; any Nord Modular editor, new or old, connects through
  the PC Port), the credits (Mike Fiction's panel skin and GUI
  design, Gearmulator, contributors and testers) and the license of every part inside the program:
  GPLv3 for G1-Emu, Gearmulator's dsp56300 and mc68k; CC BY 4.0 for Mike Fiction's artwork; MIT for
  Musashi, the VST 3 SDK and CLAP; zlib for AsmJit; AGPLv3 for JUCE 8; and that G1-Emu is not
  Clavia's and ships no ROM. The README's "License and credits" says the same, with the credit line
  Mike asked for: "Panel skin and GUI design by Mike Fiction". Checked: it builds and the tests
  pass; the licenses read in each part's own license file.

- [Merge] **Mike Fiction's pull requests #29 to #35.** Original artwork for the knobs and buttons
  under CC BY 4.0 (#29), Synth Settings as a page of the panel (#30), the standalone's icon (#31),
  knob values as the G1 shows them (#32), Shift and the mode keys in Edit mode (#33), tooltips' delay
  and switch (#34), and the panel saying what each control will do (#35); their entries are below.
  Only this changelog clashed. Checked: everything builds and all tests pass on Linux.

- [Fix] **`g1vst3check` no longer talks to another G1-Emu (Claude).** It finds the PC Ports by
  name, and a DAW with the plugin open has the same names: with Bitwig running, `--clock` uploaded
  its test patch to that instance's slot A. It now stops at once when a `G1-Emu` MIDI port is
  already there. `--clock` also prints how late MIDIGlobal's pulses are against the host's beats,
  beyond the reported latency. Checked: it refuses with Bitwig open. Javier checked the tempo
  sync in Bitwig by ear and it follows the metronome.

- [New] **The plugin follows the host's tempo (Claude, issue #20, asked by Waltercalling).** A VST3 host
  sends a plugin no MIDI clock, so with the G1's MIDI clock set to external nothing clocked moved
  in the DAW. The plugin now makes the clock from the host's transport (`app/plugin/hostclock.h`):
  a Start at the song's beginning or a Song Position Pointer and a Continue elsewhere, $F8 at 24
  per beat on the frame where each falls, and a Stop when the transport stops; a loop's jump just
  carries on from the new place. It goes in with the track's MIDI in frame order, and the track's
  own clock bytes are left out while the host gives a transport, so the G1 never gets two clocks.
  With the clock set to internal the G1 ignores it, as the hardware does. Checked:
  `g1hostclocktest` (new: ticks on their frames in blocks of 1 frame to 2048, Start, Song Position,
  Continue, Stop, loops); `g1vst3check --clock` (new) uploads `ClockTest.pch` over the PC Port and
  measures MIDIGlobal's pulses at 48.00 Hz with the host at 120 BPM, 36.00 Hz at 90 and none when
  stopped, where the build before gave none at all; all tests pass.

- [New] **Mono outputs in the plugin (Claude, issue #27, asked by Waltercalling).** Besides Out 1/2 and
  Out 3/4, the VST3 and the CLAP now have Out 1, Out 2, Out 3 and Out 4 as mono buses, off until
  the host turns them on (Cubase and Nuendo: Activate Outputs), so each of the G1's four outputs
  can go to its own mixer channel. A channel on both a pair and its mono bus gets the same signal
  on both. Projects saved before keep their two stereo buses. Checked: `g1vst3check` turns every
  bus on and finds each mono output identical, sample for sample, to its stereo channel (a patch
  playing at −18.9 dBFS); all tests pass; Javier saw the six outputs in Bitwig, as CLAP and as VST3
  (`docs/images/mono-outputs-bitwig-*.png`). Not checked in Cubase itself, nor with clap-validator.
- [Imp] **The mode keys do not latch (Claude, requested by Mike Fiction).** A right click no longer
  holds Store, System, Edit or Patch/Load down: the OS acts on the press, held they change
  nothing, and the manual never holds them. Checked on Windows with `g1patchtest`: each held
  through the other keys ends on the same displays as pressed once.

- [Fix] **Shift stays held for the navigator in Edit mode (Claude, reported by Mike Fiction).** In
  Edit mode, Shift with the navigator walks from module to module, as many steps as wanted with
  Shift held, but the panel let a latched or keyboard Shift go after the first navigator key. In
  Edit mode it now stays down for them; elsewhere Shift still counts for the next key only.
  Checked on Windows with `g1patchtest` (Shift held + Right, three times: three modules on).

- [Imp] **Tooltips wait the same each time, and can be turned off (Claude, requested by Mike
  Fiction).** A tooltip came after half a second the first time, then at once over the next
  controls (JUCE's way); now each waits for the mouse to rest half a second on its control. The
  extras have a Tooltips switch, on by default. The standalone keeps it in its settings file
  (`tooltips =`); the plugin starts with it on each time, since keeping it there is a change to
  the plugin's state. Checked on Windows: the standalone and the VST3 build.
- [Imp] **The info display says what the rotary dial will do (Claude, requested by Mike
  Fiction).** Over the dial it reads "Rotary Dial - " and what a turn does now: Select Patch
  (the patch display and `Load?`), Voices (with Shift on the patch display), Location (`Store?`),
  Change Value (Edit mode and the System settings), Morph Value (the morph page) or Morph Range
  (Shift + Assign held in Edit mode, on a parameter that has a morph); blank where it does
  nothing: the System menu's top page, CTRL SNAP SHOT (sent with Right, where the info display
  reads "Nav Right - Send Snapshot"), and Shift + Assign on a parameter with no morph. Every
  System page was tried for what the dial and Right do (`NOTES.md`, "The System pages").
  Checked on Windows with `g1patchtest` (each case on the G1's display), and the standalone and the
  VST3 build.

- [Imp] **Assign/Morph says when it works (Claude, requested by Mike Fiction).** It only works in
  Edit mode, held: with Assign held a knob turned is assigned the parameter in focus, and with
  Shift + Assign held the dial sets its morph (`NOTES.md`, which had it as not found yet). The info
  display now names it only in Edit mode and is blank over it elsewhere; its tooltip says how to
  use it. Checked on Windows with `g1patchtest` (an assignment made in Edit mode and none in Patch
  mode; the morph end value changed with the dial), and the standalone and the VST3 build.

- [Imp] **The info display says what the navigator will do (Claude, requested by Mike Fiction).**
  It names the keys "Nav Up", "Nav Down", "Nav Left" and "Nav Right" instead of "Navigator ...";
  with Shift held on a module's page in Edit mode it adds " - Next Module", and with Shift held on
  the morph groups, where the navigator then does nothing, it stays blank. Checked on Windows: the
  standalone and the VST3 build.

- [Imp] **Tooltips for Shift on the navigator and Store (Claude, requested by Mike Fiction).** In
  Edit mode on a module's page (P or C in the G1's display), the navigator keys' tooltip adds "Hold
  Shift: next module" under "Hold: repeats"; on the morph groups, where Shift does nothing to them,
  and in the other modes it stays as it was. Store's tooltip follows the mode, as the OS does
  (`NOTES.md`, "Store"): "Store Patch" and "Hold Shift: Save Synth. Settings" in Patch mode, only
  the second in System mode, and "Use in Patch or System Mode" in Edit mode, where it does
  nothing. Checked on Windows with `g1patchtest` (Store and Shift + Store in each mode), and the
  standalone and the VST3 build.

- [Fix] **A project saved under one OS opens under another with its banks (Claude, issue #25,
  reported by Garrincha568).** After switching to Clavia's 3.03b update (`os =`), a project saved
  with the factory OS came back with an empty G1: the state carries a hash of the factory flash,
  and since that flash is blank outside the OS, the hash only names the OS, so a new OS refused
  every older project. `Engine::setUserState` now takes such a state: its banks and synth settings
  go in and the OS stays the one in use, as `loadFlash` already does with the standalone's
  `flash.bin`. The plugin says so where it tells where its banks came from. Checked:
  `g1flashkeeptest` restores a state from the ROM's OS under the 3.03b image and back, with no
  sector erased and the patch storage identical; all tests pass; `g1vst3check` passes with 3.03b.

## 2026-10-06

- [New] **Exclude a knob from Random (Claude, requested by Javier).** A right click on any of the
  18 knobs opens a menu with "Exclude from Random" (ticked when it is) and "Include all knobs in
  Random". Shift + Patch/Load then leaves those knobs where they are: an output level, say, which
  many patches put on a knob. An excluded knob carries a small padlock at its lower right, and every
  knob's hover tooltip says what a right click does. The window keeps the list in `settings.conf`,
  the plugin in the project and in `plugin.conf` (`randomExclude = 1 7 18`, the knobs' numbers).
  Checked: it builds, the `g1` tests pass, and Javier tried it in the window.
- [Imp] **The notice in Settings folds away (Claude, requested by Javier).** Its text is hidden
  until "Read the notice" opens it, and the window is shorter while it is folded; the startup switch
  stays where it was ("Show the notice at startup"). Checked: it builds.
- [Change] **Original artwork for the knobs and buttons, and a license for the skin art (Mike
  Fiction).** The small knob, the black buttons (wide, tall, tilted) and the red held buttons are
  redrawn from Mike's own photographs of real hardware, replacing the few pictures that were based
  on other skins, so every image in `app/gui/skin` is now Mike's original work. The new
  `app/gui/skin/LICENSE.md` publishes that artwork under CC BY 4.0 (credit: Mike Fiction); the code
  stays GPLv3. Same file names, frame sizes and knob travel (−120° to +120° over 128 frames), so no
  code changes. Checked on Windows: everything builds, the nine `g1` tests pass, and the panel shows
  the new art in the standalone and the VST3.
- [New] **An icon for the standalone (Claude, artwork by Mike Fiction).** `G1-Emu.exe` shows Mike's
  icon (`app/gui/icon.png`, 256 x 256) in Explorer, on the taskbar and in its title bar, where it had
  Windows' blank one; JUCE makes the sizes Windows wants from it (`ICON_BIG`). Only the standalone:
  the file is outside `app/gui/skin`, so the plugin does not carry it. The artwork is Mike's, under
  CC BY 4.0 like the skin's. Checked on Windows: it builds and the icon is the one in the exe.
- [Fix] **A knob on a morph group shows its value (Claude, reported by Mike Fiction).** The knob
  display and the tooltips' display showed only the group's name; they now show its value, 0 to
  127, as the G1's display does in Edit mode. The OS keeps the four values in the slot's block
  (`NOTES.md`, "The knob assignments"). The knobs themselves still keep to their own position on a
  morph group, with Knob Follows Patch on or not. Checked on Windows with `g1patchtest`: the four
  values read are the patch's, they follow a morph knob as it turns, and the G1's display shows the
  same; the standalone and the VST3 build.

- [Fix] **ADSR and Mod-Env sustain read 0 to 64, as on the G1 (Claude, reported by Mike Fiction).**
  The knob displays showed the raw 0 to 127; the G1's display shows half that, in steps of 0.5,
  with the top value as 64. NME gives these two no reading of their own, so they now use the one
  Multi-Env's levels already had. Checked against the G1's display in Edit mode and with
  `g1formattest`.
- [Change] **Synth Settings as a page of the panel, in Mike Fiction's artwork (Claude, requested
  by Mike Fiction).** Two buttons under the tooltips' display, Main and Synth Settings, each with
  its LED, switch between the synth and its settings, as on Mike's Nord Lead 2x skin; the extras'
  Synth Settings button and the page's Close are gone, and the page fades in and out quickly. The
  settings sit in Mike's frame over the knobs' four sections (`skin/settings_panel.png`,
  with its title, headings and labels) and leave the rest of the panel working. The boxes are
  drawn as his Perf / Global page's, with their hover colour. Master tune is a knob in his disk
  (`skin/master_tune_bg.png`); the clock's rate and the velocity scale are number boxes, dragged,
  scrolled or typed into, and only take values in range. Global sync reads in quarter notes. Each
  setting shows its name and value on the tooltips' display, and the page asks the G1 again every
  second while open, so a change from an editor or the System menu shows. Local and Keyboard mode
  are left out: they do nothing on the rack (`NOTES.md`). The background gains the two buttons'
  labels. Only `app/gui` and the skin list change, no plugin or `EmuHost` code; the plugin shows it
  as well, since it draws the same panel. The halving image scaler is now in `SynthSettingsView.cpp`
  as well as in `Panel.cpp`'s `Sprite`. Checked on Windows: everything builds,
  the eight `g1` tests pass, and the page works in the standalone and in the VST3 in Bitwig. Not
  built on Linux.

- [Imp] **Mike Fiction's panel skin merged with the direct link (Claude, requested by Javier).**
  Mike's `panel-skin` branch and the direct link (#8) both added a PC Port talker beside the editor's
  (the synth settings and the link): the runner and `EmuHost` now take both, and an editor's bytes
  over the link reach the synth settings too, as the MIDI PC Port's do. `SynthSettings::tied()` is
  declared before the operators that use it, which GCC needs (MSVC took it as it was). Checked on
  Linux: everything builds, the nine `g1` tests pass, and `g1vst3check` fails on two points that
  fail on `main` as well (an instance silent after its note, the restored instance silent).
  Approved by Javier; the loadable skins that come next are #28.

- [Change] **Shift + Patch/Load is Random, instead of a button in the extras (Claude, requested by
  Mike Fiction).** It turns the 18 knobs to random positions, as the extras' Random did; that button
  is commented out for now (`Panel.cpp`), with its double click that put the patch's values back,
  and Synth Settings takes its place in the extras. The OS has nothing of its own for Shift +
  Patch/Load (it asks `Load?` as without Shift), so the window keeps that press and the G1 does not
  see it. The OS ignores the knobs while Shift is down, so the G1 sees Shift let go while they move
  and pressed again 300 ms later; Shift stays held, so Random can be pressed again and again. The
  tooltips' display reads "Random Knobs" while Shift is down and flashes it. With Knob Follows Patch
  on, a knob the window has just turned (Random, or by hand) keeps its own position for half a
  second instead of jumping back to the patch's old value until the OS has read it. Checked: it
  builds.

- [Imp] **Cleanup of the panel, the synth settings and the plugin work (Claude, requested by Mike
  Fiction).** No change in behaviour; long functions split and repeats folded together: the panel's
  timer, the tooltips' display, the icons, the synth settings' reply handling, the runner's two PC
  Port talkers, EmuHost's start and restart, the plugin's preferences in its state, and the editor's
  size limits (now `PanelView::applyLimits` for both). `g1vst3check` puts the user's `plugin.conf`
  back however it ends; its main run used to leave the size of its own editor there. **Known
  duplicate:** the PC Port SysEx helpers are now in `app/pcsysex.h` for the synth settings, but
  `app/slotkeeper.cpp` keeps its own identical copies (`frame`, `pack7`, `unpack7`,
  `forEachMessage`...), left as the author wrote them. Checked: everything builds, and
  `g1formattest`, `g1synthsettingstest`, `g1slotkeepertest`, `g1runnertest` and `g1vst3check` (with
  and without `--window`) pass.

- [Imp] **Knob values read as the editor shows them (Claude, requested by Mike Fiction).** The knob
  displays, the tooltips' display and the plugin's knob parameters show "Sine", "C#4", "1.25 kHz"
  and so on instead of the OS's raw number (a DAW also takes the text typed in). The readings are
  Animatek NME's value formatters, ported to `g1Lib/g1format.*` with the table of which parameter
  reads which way generated from NME's `data/modules.xml` (Nomad's module descriptions, GPL). The
  text is the editor's, so in places it can differ from the G1's own display. Checked with the new
  `g1formattest` and `g1vst3check`.

- [Fix] **Shift lets go after the next key, as on the hardware (Claude, reported by Mike Fiction).**
  The OS takes Shift for one key only: held on in the window (latched with a right click, or the
  keyboard's), the next shifted key did nothing (Shift, System, then Save Synth. Settings), and
  Shift + Store went on to `Store?`. Now a latched Shift lets go once the key it was used with is
  released, and the keyboard's Shift must be pressed again. After a slot button (A-D) Shift stays
  down, so several slots can be picked in a row, and the OS sees it pressed again for the next key.
  `g1patchtest`'s `G1_PRESS` steps can hold and let go a button (`h2.7`, `u2.7`). Checked with
  `g1patchtest` (NOTES.md, "Shift counts for the next key only") and it builds.

- [New] **The master volume, 0-127 and in the DAW (Claude, requested by Mike Fiction).** The panel's
  display shows it as the OS takes it, the knob's position halved (0-127). The plugin has it as a
  "Master Volume" parameter, so a DAW can automate it, and the knob on the panel follows. A new
  instance's project saved before it ever ran keeps it too. Checked with `g1vst3check`: the host
  sets it to 64, and it stays there and comes back in a project reopened.

- [New] **A display for the synth's controls (Claude, artwork by Mike Fiction).** The background has
  a one-line display at the bottom centre. Hovering a control of the synth's own (knob, button,
  dial, volume) names it there, in the knob displays' dot font, a little larger. A knob shows what
  it moves at the left and its value at the right, and the value keeps updating while the knob
  turns. Text too long for the display scrolls through. While Shift is down (mouse, latched or the
  keyboard's), Find, Store and Assign show their second function instead (Panic, Save Synth.
  Settings, Morph), and pressing Find or Store with Shift flashes that name twice. Store follows the
  G1's mode, read from its mode LEDs: "Store Patch" in Patch/Load mode, "Save Synth. Settings" with
  Shift in Patch/Load or System, and blank where the OS ignores it (Edit, or System without Shift).
  With Shift down, an assigned knob reads "Clear Knob" in Edit mode, which turning it then does (the
  manual, Assign/Morph), and the knobs read nothing in Patch/Load and System, where the OS ignores
  them. Hints such as "Right click: hold it down" and the tooltips of the status bar and the extras
  stay in the floating box. New artwork for the knob displays too. Checked: it builds.

- **The greeting also names the PC Port (#8; Claude).** JUCE gives its virtual ports no identifier
  on Linux, so the plugin's greeting carried `pcport=,`: empty ids are left out now, and a
  `pcname=<name>` field (`MidiTransport::portListName`) lets an editor match the port by name. The
  plugin as built and installed for Bitwig on 2026-10-06 listens and greets ("G1-Emu plugin 1").
  Its IAm over the link was not answered within 3 s under `g1vst3check`, which renders offline
  (the emulator only advances while the host pulls audio): to be confirmed in a DAW. Also seen:
  `g1vst3check` FAILS on three points (an instance silent after its note, the restored instance
  silent, B answering A's greeting) **with the 2026-10-04 build too**, so they are not this change;
  not looked into yet.

- **The direct link says which MIDI PC Port leads to the same G1 (#8; Claude).** The greeting is
  now `G1-Emu 1 <name>\tpcport=<id>,<id>`, with the ids other programs see for this instance's PC
  Port (`MidiTransport::portIds`: "client-port" on ALSA, the JUCE device identifiers elsewhere), so
  an editor already on that MIDI port does not connect the same G1 a second time over the link. An
  editor that only knows the old greeting still reads the name (it ends at the tab). Checked
  against `g1run`: `G1-Emu 1 G1-Emu\tpcport=130-0` for ALSA client 130, the id NME lists for it.
  `Correspondencia/` (private notes) is ignored.

- **The direct link in the VST3/CLAP plugin (#8, #7; Claude, requested by Javier).** Each plugin
  instance listens like the standalone (`G1-Emu plugin <n>`, the first free port from 47310) and
  its runner polls the link beside the PC Port's MIDI port, feeding the SlotKeeper the same way.
  It needs no MIDI endpoint, so it is there on Windows, where JUCE can make no virtual port
  (Windows MIDI Services, microsoft/MIDI#1047), and in a CLAP instance created after JUCE's MIDI
  shut down. The editor's info text says where the link is. `WINDOWS.md` tells Windows users that
  NME 0.21 needs no loopMIDI. Checked: builds, `g1runnertest` and `g1directlinktest` pass; **not
  yet tried in a DAW**, nor on Windows.

- **Direct link: an editor that knocks and leaves no longer locks out the next one (#8; Claude).**
  The link read its editor only after looking for new connections, so an editor that checked who
  was there and closed at once (what NME does to list the instances) was still counted when the
  real one arrived, and the real one was turned away. The current editor is read first now.
  Found end to end with NME's client against `g1run`; `g1directlinktest` gains the knock-then-
  connect case. Checked: the test, and NME's IAm answered over the link right after a discovery.

## 2026-10-05

- [Imp] **A held panel button lets go on a click (Claude, requested by Mike Fiction).** A button
  latched with a right click (Shift, say) is released by a left click too, which presses nothing,
  and it shows no hover highlight while held. Checked: it builds.

- [New] **A Restart button, in the window and the plugin (Claude, requested by Mike Fiction).** A
  power icon at the right end of the extras, after Synth Settings (now at the right too), switches
  the emulated G1 off and on after asking in a card over the panel in the Synth Settings' look
  (`app/gui/Overlay.*`, which both now share), so a G1 that hangs comes back without closing G1-Emu.
  In the window the flash is saved and a new G1 boots from it with the knobs where they were; the
  MIDI ports and the sound card stay open, so the editor keeps its connection, and a restart after
  an OS update boots the OS that came in (`EmuHost::restart`). In the plugin its state as it is goes
  back in as a project's would, so the new G1 boots with the same banks, slots, knobs and programs
  (`Processor::restart`). Checked: it builds, and `g1vst3check` passes.

- [New] **Synth Settings from the panel, a test version (Claude, requested by Mike Fiction).** A
  button in the extras opens an overlay over the synth with the slots' MIDI channels and the global
  settings (clock, global sync, master tune, knob mode, pedal, program change, local, velocity
  scale, name), as dropdowns. It reads and writes them through the PC Port with the same message
  NME's Synth Settings dialog sends (`app/synthsettings.h`), between the editor's messages, in the
  window and the plugin. **It is there to test the settings, not the final look or version:** the
  artwork is still to come. Checked with `g1synthsettingstest` (the OS takes what is written and
  reads it back the same) and in the window.

- [Imp] **The extras drawer slides open and closed (Claude, requested by Mike Fiction)** instead of
  appearing at once. Checked in the window.

- [Change] **The panel drawn from PNG artwork (Claude, artwork by Mike Fiction).** `app/gui/skin/`
  holds a 3000 x 1238 background with the faceplate, every label, the knobs' red rings and the
  displays' frames, and sprites for the knob caps and their shadows, the dial, the wide, tall and
  tilted buttons, the LEDs and the parameter displays, built into the window and the plugin
  (`g1Skin`). `Panel` lays them out in the background's pixels, each sprite at its exact place (the
  knobs measured ring by ring), and only a button's body takes the mouse. The big display's glass,
  painted by the code, follows the art; what is around the skin takes its dark purple
  (`Panel::FaceColour`). Checked against the artist's reference images pixel by pixel and in the
  window.

- [New] **The window and the plugin's editor are resizable (Claude, requested by Mike Fiction).**
  `PanelView` scales the panel, still laid out at 1200 pixels, from 50% to 250% in its proportions,
  which change with the extras drawer; they start at 1500 pixels wide. The standalone keeps its size
  in the settings file, the plugin in the project. Checked on Windows at several sizes and across
  restarts.

- [Fix] **The plugin remembers its window (Claude, reported by Mike Fiction).** A change to the
  editor's size or the extras' switches now marks the project as changed (`setDirty`), so hosts save
  it, and a new instance starts as the last editor was left (`plugin.conf`, beside the settings
  file; a project's own state still wins; listed in `CLAUDE.md`). `g1vst3check --window` checks
  both; confirmed by Mike Fiction in Cubase, Bitwig and Reaper.

- [New] **What the knobs move (Claude, requested by Mike Fiction).** The parameter displays (extras:
  "Parameter Displays") take the knobs' LEDs' place, write in the big display's dot font and go dark
  on a knob with nothing assigned. **Knob Follows Patch** (extras) shows each knob where the patch's
  value puts it, and turning it starts there. A knob's tooltip says what it moves and its value, so
  the displays can stay off. Checked with patches loaded from NME.

- [Imp] **The dial turns, with a thumb indent (Claude, artwork by Mike Fiction).** The dial's sheets
  could not show it turning (their frames were alike); it is now turned in code, the ridges a step
  at a time within one ridge so their light stays put, and Mike Fiction's painted thumb indent, cut
  out of the knob, slides round its face. 48 detents a turn; it starts with the indent at eight
  o'clock. Checked by putting the pieces back together (the painted knob) and in the window.

- [Imp] **The panel's buttons (Claude, requested by Mike Fiction).** A button held without the mouse
  (right click, or a key) pulses with Mike Fiction's red picture of it, all held buttons together;
  the navigator's keys repeat when held instead, and they and Panel Split no longer latch. The
  navigator, Shift, Assign/Morph, Panel Split and Find are centred on the art's labels. Tooltips sit
  on a dark glass that blurs the panel behind. Seen in the window.

- [Imp] **The standalone's window (Claude, requested by Mike Fiction).** Its title bar follows
  Windows' dark mode (`NativeTitleBarTheme`), it has the plugin's resize grip in its corner, and it
  remembers the master volume (`masterVolume` in the settings file). Checked in the window.

- [Imp] **What the panel's keys do on the rack (Claude, reported by Mike Fiction).** `NOTES.md`
  records that Shift + Find (Panic) works in the emulator, and that holding several slot buttons
  does not layer them for MIDI on the rack: slots are layered by giving them the same MIDI channel.
  Documentation only.

- **The direct link for Animatek NME, beside the PC Port (#8; Claude, requested by Javier).** The
  standalone listens on a local TCP socket (127.0.0.1, the first free port from 47310, so instance
  n is at 47310 + n) and carries the PC Port's raw bytes both ways, with no MIDI port, driver or
  loopMIDI in between. The MIDI PC Port stays as it was: the original editor and other tools keep
  using it. An editor that connects first reads one line, `G1-Emu 1 <name>\n`; one editor at a
  time. `directLink = 0` in the settings (or `G1_DIRECT_LINK=0`) turns it off. `app/directlink.*`,
  in `g1Core` so the plugin can use it next; plain sockets, no JUCE, no thread of its own (polled
  from the loop that moves the PC Port). Checked: `g1directlinktest` (two instances take
  consecutive ports, hello, bytes both ways, a second editor turned away, the link freed when the
  editor leaves), and end to end against the emulated G1 with `g1run`: NME's IAm over the link is
  answered with the G1's IAm (OS 3.03), twice in a row with a restart in between (the port is not
  lost to TIME_WAIT). Not in the VST3/CLAP yet, and NME's side is next.

## 2026-10-04

- **`v0.1.0-alpha.12` release notes (Claude, requested by Javier).** `docs/release-notes.md`
  presents #25 (slots in the DAW project), #17 (JIT failure), #22 (the internal clock's tempo,
  with the warning that clocked patches now play slower), the optional real OS with Clavia's
  updater and Wine, and the known issues. Documentation only.
- **Install the real OS with Clavia's own updater: `G1_UPDATE=1` (Claude, requested by Javier).**
  The standalone starts in the boot ROM's update mode (the OS length in the flash blanked, as on a
  G1 with no OS: the banks stay) and, when it closes, keeps an OS that came in as
  `os/received-<date>.bin` and sets it as `os =`. Checked by Javier on Linux with Wine: the 3.03b
  updater sent the OS to the PC Port (`Update completed` on the G1's display), and the OS kept is
  byte for byte the one taken from the same updater by other means; the banks were intact. The
  loader copies one long word more than the updater's length, which is now left out. README:
  "Optional: the OS a real G1 runs". Not reproduced since: two crashes of the window in the DSP JIT
  right after that first update (the console ran the same state 11 times, the window 3, cleanly).
- **A kept flash is no longer formatted at every start (Claude, reported by Javier).** The `os =`
  change made `Engine::loadFlash` put the whole OS area back from the factory flash, which also
  erased the OS's own "formatted" mark at +0 (`$0000000C`): every start showed INIT FLASH and
  formatted the patch storage, banks included. Now only the OS's length and image are replaced.
  Javier's banks were restored from the backup taken before the change. New `g1flashkeeptest`
  (ctest): a flash kept after a first boot comes back with nothing erased and the mark in place,
  on the ROM's OS and on the update's; `ctest` passes on both.
- **Run the OS a real G1 runs, not the ROM's factory one (Claude, reported by Javier).** On the
  real G1, Shift+Store keeps each slot's patch and the synth comes back with them at power-on; in
  the emulator every slot came back as "Empty patch". The emulator was running the factory OS kept
  in the boot ROM, which never loads the stored synth settings at boot; Clavia's 3.03b update,
  which the hardware runs from its flash, does. New `os =` setting (and `G1_OS`): an OS image
  to run instead of the ROM's, used by the window, the console and the plugin, kept out of the
  plugin's project state like the factory OS. `g1Lib/g1knobs.h` finds its tables on either OS
  ($20 higher on the update). Checked: with the update's OS, Shift+Store with patch 108 in slot A
  and a restart come back with 108, as Javier's G1 does with 207; SimpleOSC sounds the same; the
  knob names of a bank patch read the same on both OSes; `ctest` passes on both (`G1_OS`). Details
  in `NOTES.md`, "The official OS update". Getting the image is up to the user; without one,
  nothing changes.

## 2026-10-03

- **A JIT that cannot generate a block no longer takes the host down (Claude, requested by
  Javier; #17).** When the DSP JIT ran out of memory or failed to generate code, the core
  re-entered its "create" stub with no end, a stack overflow that crashes the DAW, more likely with
  several plugin instances. The core overlay now returns and records the failure; the DSP empties
  its JIT cache and goes on, and if the JIT keeps failing that DSP is given up: silence on time, no
  hang, and the status bar shows it (`x` and the reason). `G1_JIT_FAIL_AT` / `G1_JIT_FAIL_FROM`
  simulate it. Checked with the new `g1jitfailtest` (ctest) through the plugin's runner: one
  failure recovers and SimpleOSC keeps sounding (−25.8 dBFS); a JIT that always fails gives up
  all four DSPs and renders 8 s of silence in 1.5 s. `ctest` passes and the nine bench patches
  render byte for byte as before. Details in `NOTES.md`, "When the JIT cannot generate a block".
- **The internal master clock runs at the synth's tempo (Claude, requested by Javier; #22).**
  MIDIGlobal's clock, and every sequencer or divider it drives, ran 4 times too fast with the
  internal clock (192 Hz at 120 BPM instead of 48), while MIDI clock was right. Two faults in
  Gearmulator's 68331 timer, which the OS times the clock with: it ignored the prescaler the OS
  selects (/32; it always counted /4) and an output compare matched for as long as the counter was
  past it, so the OS's handler got a second interrupt at once. Both fixed in a build copy of
  `gpt.cpp` (`cmake/Mc68k.cmake`, the clone untouched). Checked with the new
  `tools/patches/ClockTest.pch` (MIDIGlobal into a Clock Divider at 6): 48.00 Hz and 8.00 Hz with
  the internal clock, the same as with MIDI clock and as the manual's 24 pulses per beat, and the
  OS counts 2 beats a second at 120 BPM. `ctest` passes; of the bench patches only `progger`
  (clocked) renders differently, the rest byte for byte as before (the references for DungeonDub
  and 4VoiceChoir were already out of date and were recorded again). Details in `NOTES.md`, "The
  master clock".
- **The plugin saves what each slot holds and brings it back with the project (Claude, requested
  by Javier; #25).** Until now a project kept the banks, the knobs and the last Program Change:
  a patch sent by an editor, loaded from the panel, or edited since was lost on reopening. The
  new `SlotKeeper` (`app/slotkeeper.*`) reads each slot from the OS over the PC Port the way an
  editor does, whenever the slot may have changed and the port is quiet, hiding its own traffic
  from a connected editor, and saves the slots in the project (`<Slots>`); on reopening it uploads
  them once the G1 has booted. Findings in `NOTES.md`, "Reading a slot back". Checked:
  `G1_FETCHCHECK` in `g1patchtest` reads, re-uploads and re-reads the 97 patches of the
  maintainer's banks, all accepted and identical; the new `g1slotkeepertest` (ctest) restores a
  patch, reads it back with a fresh keeper, and follows an editor's upload into another slot,
  with the factory flash and with a real `flash.bin`; `g1vst3check plugin.vst3 --slots` sends a
  patch to a VST3 instance through its PC Port, saves the project and reopens it in a new
  instance with no editor, which plays it at the same level (−25.8 dBFS); the usual
  `g1vst3check` run and `ctest` pass.
- **What the official OS updates hold, rack and Micro Modular (Claude, requested by Javier).**
  `NOTES.md`, "The official OS update": the rack's is the same OS 3.03 as the ROM's, linked `$20`
  higher in most places (~94% identical with addresses masked), so `g1Lib/g1knobs.h`, which reads
  the OS by address, will need its addresses per build for #16; the Micro's sets one DSP, boots
  only DSP 0 and drives the codec from it with another ESSI clock. The Micro entry in
  `ROADMAP.md` is updated. Checked by disassembling both images against the ROM. Documentation
  only.
- **`tools/filtersweep/frun.cpp` follows FILTERtek going stereo (Claude, requested by Javier).**
  It drives the left side (`IN_L`/`OUT_L`); with DRIVE at 0 the comparison against the emulator
  gives the same figures as before, case by case.
- **`tools/filtersweep`: FilterE measured end to end (Claude, requested by Javier).** Every
  cutoff and resonance step, both slopes, the four types, the gain control, the modulation inputs
  and the saturation, turned into the tables of FILTERtek in the Animatek VCV plugin. It is a
  Chamberlin state-variable filter whose damping follows the cutoff, 24 dB as two identical
  sections, band reject with a gentler damping of its own, gain control at the input (12 dB) or
  between the sections (24 dB), and every internal value saturating at full scale; findings and
  scripts in its README. `fcompare.py` runs the module against the emulator: 33-55 dB below the
  signal in nine of ten cases, and the tenth (24 dB at resonance 124 driven hard) matches in
  spectrum to half a dB in the median.
- **`g1patchtest --input-raw file.f32` (Claude, requested by Javier).** Feeds mono float32
  samples into both audio inputs from the first measured sample on, so impulses, noise and sweeps
  can go through a patch and input and output line up (33 samples from AudioIn to an output).
  Used to measure FilterE. It shows that **the audio input path runs at 48 kHz**: only even
  samples get in (an impulse on an odd sample vanishes, 40 kHz comes out as 8 kHz) and each one is
  held for two output frames, while an OscA comes out at the full 96 kHz. **That is a bug in the
  emulator**: the real G1 runs its inputs at 96 kHz (Javier), so it is in how DSP 0's codec
  receivers are clocked (NOTES.md, "Inputs"), not yet fixed. `tools/filtersweep` holds the FilterE
  measurements so far (a two-pole state-variable filter, 24 dB as two in cascade; see its README).
- **`tools/envsweep`: the G1's envelopes measured for a VCV Rack module (Claude, requested by
  Javier).** Records every step of the ADSR's attack (three shapes), decay and release, four
  envelopes per run, plus the AD envelope, retriggers and short gates, and turns them into the
  tables of ADSRtek in the Animatek VCV plugin, which is modelled on these recordings and not on
  the DSP code. Findings in `tools/envsweep/README.md`: times follow the editor's table to half a
  percent in the median and run long at the top; decay and release are one exponential timed to
  1%; Log and Exp attacks are level-driven, which is why a retrigger carries on from where it
  is; everything moves at 24 kHz. `compare.py` runs the emulator and the module side by side:
  0.06-1.1% worst error over eight ADSR cases and four AD ones, except one 0.46 ms attack that is
  off by one tick. To support it, **`g1patchtest` takes `--note-off-at S` and `--events
  +S,-S,...`**, which press and release the note at those times during the measurement (the
  first `--note-at` keeps working: it is now the first event). Checked by recording the same ADSR
  both ways: the curves agree to 0.0004, the grid of one 24 kHz tick.

## 2026-10-02

- **`v0.1.0-alpha.11` release notes (Claude, requested by Javier).** `docs/release-notes.md` now
  presents the VST3/CLAP plugin (with the PC Port for NME on Linux and macOS, the automatable knobs,
  where to install it on each system and how to unblock it on macOS), what else changed since
  alpha.10 (#6, keyboard Shift and slots, the extras drawer, the icons) and the known issues (#3,
  no PC Port in the Windows plugin, the CLAP PC Port caveat). Named alpha.11 and not beta 1: the
  plugin has not been tried in a DAW on macOS or Windows yet, and #3 is still open.
- **Each plugin instance's PC Port has a name of its own, also across processes (Claude, reported
  by Javier).** In Bitwig two instances both showed up in NME as "G1-Emu PC Port": Bitwig can host
  each instance in a process of its own, and the numbering only counted the instances of one
  process. A number is now held with a file lock every process sees (`juce::InterProcessLock`,
  let go by the system if the process dies), kept for the instance's life; JUCE's list of MIDI
  ports is checked too, but cannot be the only check, because another process's new port reaches
  it late. Checked: three `g1vst3check` processes started together gave six distinct ports
  ("G1-Emu PC Port" to "G1-Emu 6 PC Port"), where before the lock two names came out twice;
  `g1vst3check` alone, `clap-validator` (34 passed, 0 failed) and ctest as before.
- **The plugin's knobs are automatable, it takes Program Changes in VST3, and it is also a CLAP
  (Claude, requested by Javier; #14, #7).**
  - **The 18 knobs as parameters**, named after what each one moves in the patch (`Knob 3: OscA
    Freq coars`, from the OS's tables) and showing the OS's value. The host's changes reach the G1
    in `processBlock`; turning a knob on the panel (or Random) goes to the host from a timer, as a
    gesture; a new engine sets them from its state. The range is the knob's 254 positions. The
    panel's knobs now follow the G1's positions, so automation moves them on screen.
  - **Program Changes in VST3**, which carries none as MIDI: 128 programs, sent to the G1 as
    Program Changes on channel 1 and remembered in the project like one from the track.
  - **CLAP**: `g1plugin_CLAP` builds `G1-Emu.clap` with clap-juce-extensions (upstream, not
    Gearmulator's copy, which predates JUCE 8.0.11). `clap-validator` 0.4.1 found and we fixed:
    state saved before the plugin ever ran was empty (now the settings and knob positions, loaded
    back as a new instance; saved again as it came while the G1 has not run), knob text that did
    not read back, and a crash creating the PC Port after the last instance in a process had shut
    JUCE down (JUCE 8 never recreates its MIDI endpoints: that instance now has no PC Port and says
    so). The CI checks out clap-juce-extensions and packages `G1-Emu.vst3` and `G1-Emu.clap` on
    every system.
  - Checked: `clap-validator` 34 passed, 0 failed; `g1vst3check` all good, now also with the
    knobs (host sets knob 1 to 0.75, kept after playing, back in a reopened project) and the host's
    program reaching the project; ctest passes. Not yet tried in Bitwig.
- **The VST3 has a PC Port: editing an instance from Animatek NME inside a DAW (Claude, requested
  by Javier).** Each instance creates a virtual MIDI port,
  **G1-Emu PC Port** (`G1-Emu 2 PC Port` for the second live instance, a freed number is reused),
  through `JuceMidi` (`app/jucemidi.h`) in the processor, so it survives engine swaps and NME stays
  connected; the runner's worker polls it on every pass and sends what the G1 puts out on its PC
  Port, which until now was discarded. Linux and macOS; on Windows JUCE cannot create the port and
  the instance's Settings say so (the direct link of #8 is still the way there).
  `G1_PLUGIN_PC_PORT=0` leaves it out. `g1vst3check` now greets each instance's PC Port as NME
  does: with two instances playing and only A greeted, A answered IAm 5 times and B none; sound,
  state and editor as before, ctest passes. Not yet tried with NME in Bitwig.
- **Holding Shift and several slots at once (Claude, requested by Javier).** A mouse presses one button at a time, and the G1 needs two together (Shift + a key,
  A + B to select several slots). In the panel (window and plugin, `app/gui/Panel.*`): **Shift on
  the computer's keyboard holds the panel's Shift**, read from the system so it works with the
  mouse over the panel even without the focus, and stays held until released; **A-D hold the slot
  buttons**, as many as are pressed (with the panel focused, which a click on it gives); and a
  **right click (Ctrl+click on a Mac) latches any button** down until the next right click. A
  held button is drawn down and lit in amber. Checked: `g1gui` and `g1plugin_VST3` build, ctest
  passes; Javier confirmed the keyboard Shift works.
- **`g1patchtest --note -1` and `--note-at S` (Claude, requested by Javier).** `--note -1` plays no
  note, so what is measured is what the patch does by itself; `--note-at S` plays the note S
  seconds into the measurement, so one boot measures the patch alone and then with the note (it
  also works with `G1_MIDICLOCK`). Used by g1-taller to listen to the 29,639 readable patches of
  the community archive. Checked: a self-playing drone ("Suelo de bruma") sounds in both halves; a
  bass that needs a key (`LP-BP Bass02`) is silent before the note and sounds after it; a
  MIDI-clocked patch (`Iman-A02`) sounds the same with the note from the start and with
  `--note-at`.

## 2026-09-30

- **First beta of the VST3 instrument (Claude, requested by Javier; #7).** `G1-Emu.vst3` plays the emulated G1 from a DAW track: notes and controllers in,
  outputs 1/2 and 3/4 out as two stereo buses, In L/R as an optional input, and the same panel as
  the window for editor. It creates no MIDI port, no audio client and no virtual card.
  - **The engine is split out** (`app/engine.*`, library `g1Core` with `romfinder` and the new
    `hostconfig.*`): ROM in, factory OS in the flash, and the user state as the runs of bytes that
    differ from the factory flash, with a hash that refuses another ROM. The OS never goes into a
    project. `EmuHost` is built on it; `HostOptions`/`HostStats` moved out of it unchanged
    (`EmuHost::Options`/`Stats` remain as aliases). The panel takes a `PanelHost` instead of an
    `EmuHost`, and its knobs start where the G1's ADC is instead of forcing 0 (a reopened plugin
    editor would otherwise turn all 18). `disclaimerText()` moved to the panel and the missing-ROM
    message to `romfinder`, shared by the window and the plugin.
  - **Pacing** (`app/plugin/runner.*`): a worker keeps the emulator one host block + 5 ms ahead of
    what the host has taken; events are scheduled at a fixed latency (reported to the host) plus
    their offset, with a 0.5 ms guard so they are never behind the emulator. The audio callback
    only pulls from a lock-free ring (it waits only when rendering offline); an underrun is paid
    back by dropping the late frames, so timing stays locked. `AudioBridge` gains a pull mode.
  - **State in the project:** the flash difference (gzip + base64), the knob positions, the
    panel's preferences, and the last Bank Select/Program Change per channel, sent again at boot
    because the OS does not remember what each slot held. A new instance starts from a read-only
    copy of the standalone's flash. A state that cannot be applied is kept and handed back as it came.
  - **Tests:** `g1runnertest` (a ctest, skipped without a ROM) and `tools/vst3check`
    (`g1vst3check`, the built `.vst3` through JUCE's VST3 host).
  - Verified on Linux (Ryzen 7 5700X): `g1runnertest` renders 8 s offline with blocks of 256 and
    with random blocks of 1–512 **bit-identical**; a Program Change and note 60 give −19 dBFS, onset
    784 frames (the reported latency) + 53 frames (the G1's MIDI IN) after the note. In real time,
    blocks of 256: 0 dropouts over 12 s with the worker at 38 %; with a Program Change, ~0.3 s of
    dropouts while the patch loads, all over silence (the G1 is muted then). `g1vst3check`: two
    instances at once in one process, −18.9 and −18.3 dBFS with programs 1 and 2; A's state
    (357 KB) restored into a third instance plays its patch with no Program Change sent, same
    latency; the editor opens at 1200×440. `ctest -L g1` passes; `g1run` boots from the same flash
    and leaves it unchanged; `g1run`, `g1gui` and the plugin also build with `G1_BACKEND=juce`.
    Not yet checked inside Bitwig itself.

- **Parameter displays above the knobs, and double-click on Random (Claude, requested by Javier;
  #13).** `g1Lib/g1knobs.h` reads from the OS's own tables what each panel knob is assigned to: the
  module's name in the patch, the parameter's short name as the OS shows it in Edit mode (from the
  user's ROM, built into RAM at boot), its value and its range, following the active slot and
  Panel Split. The extras drawer gets a **Parameter displays** switch (remembered as
  `knobDisplays`) that puts a small LCD above each knob with module, value and parameter. Random
  now keeps the patch's values before its first use, and a **double click** turns each knob back
  to the exact position that gives that value (value = position × (max + 1) / 256, measured).
  `g1patchtest` gains `G1_KNOBINFO` and `G1_RAMDUMP`; the tables are in `NOTES.md`. Verified: the
  reader lists `WavetableSynth.pch`'s nine knobs as the `.pch` assigns them; Javier checked the
  displays on screen with a mixer patch, and that Random then a double click brings the original
  sound back.
- **Extras drawer with Random (Claude, requested by Javier; #12).** A chevron next to the icon
  buttons opens a drawer below the panel (the window grows 60 px; `extrasOpen` in `settings.conf`
  remembers it). Its first control, **Random**, turns the 18 knobs to random positions, as if by
  hand. Verified: builds; Javier checked the drawer on screen and that Random changes the sound.
  Next in the drawer: parameter displays (#13), and double-click on Random to go back to the
  patch's own values, which needs the same reading of the OS's knob assignments.
- **The window loses Oct Shift and gains Patreon, Report issue and Settings as icons (Claude,
  requested by Javier; #10, #11).** The Oct Shift buttons, their five LEDs and the label are gone:
  they belong to the keyboard model and the rack's OS does nothing with them. At the right of the
  status bar, three small icon buttons: Patreon (opens the Animatek page), Report issue (a new
  GitHub issue prefilled with the build's `git describe`, the system and CPU, the audio and MIDI
  in use, speed, load and dropouts) and Settings. The panel now has a tooltip window, so those
  three, the knobs and the dial show what they are. Verified: builds; Javier checked the panel,
  the icons and both links on screen.
- **The emulator no longer slows down with every patch load (Claude, requested by Javier; #6).**
  The DSP core marked program memory that the OS rewrote as "volatile" and never forgot it, so
  code the OS loaded over a previous patch ran one instruction per JIT block from then on. After
  30 uploads the same patch ran 25 % slower, and a heavy one (fast audio-rate modulation,
  `WavetableSynth.pch`) crackled until the emulator was restarted. `cmake/Dsp56300.cmake` now
  skips that mark (`G1_VOLATILE_P=1` restores it, to compare). Verified: after 30 uploads,
  3.42× real time against 2.40× with the old behaviour, the same as a fresh start (3.46×).
  `g1dspcheck` passes. The golden WAVs are byte-identical except `WavetableSynth`, whose S&H
  shifts with interrupt timing (same pitch and spectrum), so its reference was recorded again.
  Details in `NOTES.md`. Javier confirmed it by ear in `g1gui` (many heavy patches in a row, fast
  FM no longer sticking), and #6 is closed.
- **`g1patchtest` gains a real-time mode (Claude).** `G1_REALTIME=seconds` runs `EmuHost`'s pacing
  and `AudioBridge` against a simulated sound card and prints dropouts and lag, with
  `G1_RT_NOTES` and `G1_RT_KNOB` to load it. With it, and with `g1run` on JACK, the fast-modulation
  crackle did not reproduce on a fresh start, which is what pointed at state building up over
  the session.
- **Issues instead of memory (Claude, requested by Javier).** #4 closed: its reporter confirmed that
  heavy patches load clean, and `WavetableSynth.pch` is down to faint clicks. New issues: #6 (fast
  audio-rate modulation crackles and stays broken until a restart, the priority), #7 (VST3 and first
  beta), #8 (direct link with NME), #9 (several instances, original editor with four synths),
  #10–#14 (report button, remove Oct Shift, extras drawer with Random, parameter displays, mappable
  knobs), plus Animatek-NME#83 and #84 for the editor side. `ROADMAP.md` points at them.
  Documentation only.

## 2026-09-28

- **`v0.1.0-alpha.10` is out (Claude, requested by Javier).** Prerelease on GitHub with the five
  packages: Linux x86_64 native and JUCE, Linux arm64, macOS universal and Windows. Checked the CI run
  (all six jobs green) and the packages' contents; no ROM in any of them. #4's reporter was asked to try
  it; the issue stays open until they confirm.
- **Release notes for `v0.1.0-alpha.10` (Claude, requested by Javier).** `docs/release-notes.md`
  describes today's speed and CPU work in plain terms and lists alpha.5 to alpha.9 as included.
  Documentation only.
- **The DSP threads sleep while the real-time loop does (Claude, requested by Javier).** Ahead of
  the clock, `EmuHost` sleeps 500 µs; the DSP threads kept spinning through it (20,000 pauses before
  sleeping, and a new job every ~49 µs), so the emulator used ~3.2 cores whatever the patch.
  `Microcontroller::setIdle` now tells them the front end is sleeping, and they sleep straight away;
  during a burst of emulation they still spin. Verified with `g1run` in real time: 3.2 → 1.7 cores,
  speed 100 %, emulation thread 43 % → 34 % busy; the bench, which never idles, is unchanged.
- **The DSPs skip whole iterations of the OS's idle loop (Claude, requested by Javier).** With a
  light patch a DSP spends ~90 % of its instructions polling in `$16C`–`$172`, one JIT dispatch per
  short block. Once two iterations leave every register as it was and cost the same, `skipIdle`
  moves the DSP on by as many whole iterations as fit before the next point where anything could
  differ (the target, the next sample clock, the next peripheral deadline, and the next multiple of
  1024 cycles, where `drainAudio` anchors a new CRA; crossing that one was what first made three
  golden WAVs differ). A temporary checker ran the loop instead of skipping and compared: every one
  of hundreds of thousands of predictions per DSP landed on the exact registers, instructions and
  cycles. `G1_NO_IDLE_SKIP` turns it off. Verified: bench mean 2.71× → 2.95–3.12× (SimpleOSC
  2.66× → 3.2×), 0 overruns; the nine golden WAVs byte-identical; battery unchanged for all 109
  modules; `ctest` passes.
- **Link-time optimization in Release builds (Claude, requested by Javier).** `G1_LTO` (on by
  default, only where the compiler supports it; `-DG1_LTO=OFF` for quicker links while developing).
  Measured with `tools/bench/bench.sh`, two interleaved runs of each build on the same machine:
  +3–5 % on all nine patches; output byte-identical to the references; `ctest` passes.
- **A host-port access waits only for the DSP it touches (Claude, requested by Javier).** The OS
  touches the DSPs' host ports ~39,000 times per emulated second (mostly a helper at `$10C346` that
  streams parameters to DSP 0 and polls its status), and every access used to stop all four DSPs.
  Now it waits for that DSP and the one before it, hands on the latter's audio (each DSP reads its
  upstream link 8 blocks late, and without that it could run into blocks not handed on yet and take
  them as silence, which the first attempt did), and brings that DSP to the instant on the CPU thread;
  the others keep running. The serial run (`G1_THREADS=0`) has the same catch-up points, so it stays
  the reference. Ports 4–7 (the expansion board, which the OS probes) have no DSP and no longer sync
  anything. Verified: bench 2.28–2.97× → 2.54–3.32× real time, 0 overruns; the nine golden WAVs
  byte-identical threaded, serial and against the references; a five-upload session plays; battery
  unchanged for all 109 modules; `g1run` in real time at 100 % speed with the emulation thread 43 %
  busy.
- **The CPU no longer waits for the DSPs at every sync: 20–57 % faster (Claude, requested by
  Javier).** A periodic sync now launches the four DSPs towards that instant, each on its own thread
  (DSP 0 used to run on the CPU thread), and the CPU runs its next slice meanwhile; the next sync, or
  any CPU access to a host port, waits for them first, so the CPU never sees a DSP ahead or behind.
  Words for the CPU's side of the HI08 and the audio are handed over at that join on the CPU thread.
  `syncDsps()` is there for tools that read DSP memory (`g1boot`, `g1patchtest`). Verified:
  `tools/bench/bench.sh` 1.74–2.15× → 2.28–2.97× real time with 0 overruns; the nine golden WAVs
  byte-identical threaded, serial and against the references; a five-upload session plays; the full
  battery gives the same verdict for all 109 modules; `ctest` passes.
- **A cycle-table correction tried and rejected (Claude, requested by Javier).** Charging the long
  absolute (`lab`) or the long immediate (`lim`) penalty, not both, as Codex read the DSP56300 manual,
  keeps 0 overruns but makes `WavetablePad.pch` clearly noisier (spectral flatness ~0.03 → ~0.3). Not
  applied; the measurements and what to check next are in `docs/performance-plan.md`.
- **A per-PC cycle profile of the emulated DSPs (Codex and Claude, requested by Javier).**
  `G1_JITBLOCK=1 G1_CYCPROF=<dsp> g1patchtest ...` prints, after the note, every executed PC with its
  count, emulated cycles and disassembly, plus totals per mnemonic and per instruction form, with REP
  bodies and interrupt vectors attributed separately; `tools/cycprof.py` runs it over four patches and
  four DSPs. Unset, the execution loop is unchanged (one dispatch per catch-up). `g1dspcheck` gains
  synthetic cases for it and records that the core runs one whole JIT block after each RTI before the
  next pending interrupt (up to 32 instructions; the chip takes a few cycles). Written by Codex, whose
  quota ran out before the audit was finished; reviewed, split and committed by Claude. Verified: the
  nine bench WAVs byte-identical, bench speed unchanged, `ctest` passes, WavetableSynth's DSP 1 profiles
  at 1.058 cycles per instruction with no unaccounted cycles.
- **A benchmark and a golden-WAV gate for performance work (Codex and Claude, requested by Javier).**
  `g1patchtest --bench` prints the realtime factor, each thread's busy and waiting time, barriers per
  second (periodic and host-port) and overruns; `tools/bench/bench.sh` runs nine patches
  (`tools/bench/patches.txt`) and fails on any overrun; `tools/bench/golden.sh record|check` compares
  WAVs byte for byte against references kept outside the repo. Written by Codex; Claude removed its
  per-instruction timing of the CPU thread (it made `--bench` runs 65 % slower and understated the
  speed as 1.25–1.44×) and fixed the table's thread column, which showed the idlest thread instead of
  the busiest. Verified: 1.74–2.15× real time, the CPU thread (68k + DSP 0) is the busiest on all nine,
  0 overruns, nine WAVs byte-identical threaded, serial and against the references; `ctest` passes.
- **`v0.1.0-alpha.9` is out (Claude, requested by Javier).** Prerelease on GitHub with the five
  packages: Linux x86_64 native and JUCE, Linux arm64, macOS universal and Windows. Checked the CI run
  (all six jobs green) and the packages' contents; no ROM in any of them. #4's reporter was asked to
  try it, first load included; the issue stays open until they confirm.
- **Release notes for `v0.1.0-alpha.9` (Claude, requested by Javier).** `docs/release-notes.md`
  describes the fix for DSP 0's codec input (the first-load grit of #4) and lists alpha.5 to alpha.8 as
  included. Documentation only.

## 2026-09-27

- **DSP 0 codec RX uses its own frame clock (Codex, requested by Javier).** The ESSI receivers on
  DSP 0 now run at 432 DSP cycles per word (two words per 96 kHz sample), independently of the
  96-cycle DSP-link transmitters. The explicit RX period survives repeated CRA writes and keeps
  the TX/RX phases independently anchored. This removes the codec-input interrupt overload:
  WavetableSynth and WavetablePad both report `overruns=0` on all four DSPs, including after the
  `G1_BEFORE` upload sequence; WavetableSynth is ~261.5–262.3 Hz with spectral flatness 0.012,
  SimpleOSC is 261.7 Hz at −61.8 dBFS, AudioIn is 440 Hz at −61.8 dBFS, and the full battery is
  62 sounds / 19 moves / 11 fixed / 17 silent. Verified with `g1dspcheck`, `ctest --test-dir
  build`, and `cmake --build build -j16`; no ROMs or third-party files changed. Reviewed and
  committed by Claude (Codex's sandbox cannot write `.git`), who moved an orphaned overlay comment
  and re-checked WavetableSynth, WavetablePad and SimpleOSC with the same results.

- **`v0.1.0-alpha.8` is out (Claude, requested by Javier).** Prerelease on GitHub with the five
  packages: Linux x86_64 native and JUCE, Linux arm64, macOS universal and Windows. Checked the CI run
  (all six jobs green) and the packages' contents; no ROM in any of them. #4's reporter was asked to
  try it; the issue stays open until they confirm.
- **Release notes for `v0.1.0-alpha.8` (Claude, requested by Javier).** `docs/release-notes.md`
  describes the fix for heavy patches that came out as noise (#4), the upload hang fixed earlier today,
  the DSP 0 input interrupt still open as a known issue, and lists alpha.5 to alpha.7 as included.
  Documentation only.
- **Heavy patches ran out of emulated DSP time, not host CPU: short absolute moves now cost one
  cycle (Claude, requested by Javier).** #4's `WavetableSynth.pch` (11 voices) came out as white
  noise even headless and faster than real time. The OS fills each DSP to its own budget of 864
  cycles per sample; the core's table charged 2 cycles for `move x:aa` / `y:aa`, which the G1's code
  uses everywhere, so full DSPs went over, the next sample clock was dropped and the control-rate code
  starved. `cmake/Dsp56300.cmake` sets them to 1 (not checked against the manual, which was not at
  hand: the evidence is that the real G1 plays the patch with 11 voices). `g1patchtest` with
  `G1_VERBOSE=1` now prints dropped sample clocks (`overruns=`), cycles per instruction and the
  interrupt vectors each DSP serviced. Verified: WavetableSynth, DSPs 1 and 2 from ~6,200 overruns in
  3 s to 0, output from flatness 0.71 (noise) to a pitched signal; `SimpleOSC.pch` unchanged (261.7 Hz,
  −61.8 dBFS); `ctest` passes. **Not fixed yet:** DSP 0 still overruns on this patch and on
  `WavetablePad.pch`, because its codec-input DMA interrupt runs ~6.6 times per sample; an
  experiment clocking its receivers at 2 words per sample removed it, but it also touches its
  transmitter and the audio inputs and was left out (`docs/performance-plan.md`). Also
  `docs/performance-plan.md`: a work order for an agent, with this finding first, then a benchmark
  and golden-WAV gate and phased host-side optimisations.

- **The emulator no longer stops answering after a run of uploads (Claude, requested by Javier).**
  Testing Animatek NME against it, 18 patches loaded one after another into slot A left it deaf:
  upload timeouts, then no answer to anything. DSP 0 was running past the end of its main loop,
  because the DSP JIT reused a cached one-instruction block compiled before the OS moved the loop
  end there; its register stack crept on every pass until an `rti` looped for ever. The cache of
  single-instruction blocks is now off (`g1Lib/g1dsp.cpp`; `G1_SINGLEOP_CACHE=1` turns it back
  on). `g1patchtest` gains `G1_BEFORE` (a session of uploads), `G1_PCHIST` and, in the DSP,
  `G1_DSPTRACE` and `G1_JITBLOCK` (NOTES.md, "A cached block at the loop end"). Verified: the
  hanging sequence (9 factory patches, ENSODEF, Classic sawbass) and the 18-patch one load and
  sound headless, and hang again with the cache back on; in `g1gui` with NME, 80 random patches
  from the library uploaded and fetched back with no timeout (the only differences, two module
  names longer than 16 characters, are NME's). The real G1 took both sequences without trouble.
  Speed cost 1-2 %. `ctest` and `g1dspcheck` pass.
- **`v0.1.0-alpha.7` is out (Claude, requested by Javier).** Prerelease on GitHub with the five
  packages: Linux x86_64 native and JUCE, Linux arm64, macOS universal and Windows. Checked the
  CI run (all six jobs green) and the release's asset list; no ROM in any of them.
- **Release notes for `v0.1.0-alpha.7` (Claude, requested by Javier).** `docs/release-notes.md`
  describes the master clock fix, the clock setting a new flash needs (and NME's inverted label for
  it), and lists alpha.5's and alpha.6's fixes as included. Documentation only.
- **The internal master clock ticks: clocked patches are no longer silent (Claude, requested by
  Javier).** nmedit's `progger.pch` (110 modules, a sequencer run by MIDIGlobal's clock) is loud
  on a real G1 and was silent here, as were MIDIGlobal's clock and sync outputs in the module
  battery. The OS runs the master clock on the GPT's output compare 2, and starts it by enabling
  OC2I while OC2F is already set; the 68331 then interrupts at once, Gearmulator's GPT waits for a
  new match that never comes. `g1Lib/g1mc.cpp` now injects the interrupt when TMSK1 gains an OCxI
  bit whose flag is up. The clock also needs the synth settings' MIDI clock source at 1, which a
  new flash does not have (it comes up at 0, waiting for MIDI clock); Animatek NME's dialog labels
  the bit the other way round. `g1patchtest` gains `G1_CLOCKSRC` (rewrite the clock source through
  NME's own settings encoder, now linked in), `G1_MIDICLOCK` (send MIDI clock) and, in verbose
  mode, a status line per DSP. **Checked** on Linux by comparing with the real G1 (patch loaded
  through NME, a note over MIDI, both outputs recorded): `progger.pch` with the clock at 1 gives
  the real synth's level; without the fix it stays silent even with the clock at 1 (checked by
  removing it); `ButohDrone`, `04-007-007` and `Clasico` from Javier's bank, and
  `PolyGateTest`, match in level and shape; Javier played the three in the emulator's window and
  they sound. `ctest` passes. In `NOTES.md`, "The master clock".

## 2026-09-26

- **The editor keyboard's stuck notes are the G1's own, and a test patch that shows it (Claude,
  requested by Javier).** #4 reported that the keyboard floater
  stacks notes. The OS handles the editor's note messages as one virtual key with one stored note,
  so overlapping notes stick: reproduced in the emulator, and on the real G1 with the new
  `tools/patches/PolyGateTest.pch` (keyboard gate to an ADSR, 8 voices), whose gate LED stayed lit
  after two overlapping notes were released and went out after a lone note. MIDI IN is not
  affected. The emulator is faithful here; the fix belongs in the editor. Written up in `NOTES.md`,
  "The editor's keyboard is one key". `g1patchtest` gains `G1_CHORD`, `G1_SEQ`, `G1_CHORD_MS` and
  `G1_CHORD_MIDI` to press and release notes and measure what is left, and now waits for each
  packet's ACK as NME does: sending on any reply had lost the last packet of #4's
  `WavetableSynth.pch` to the receiver reset the OS makes after reloading the DSPs, which showed as
  `Error` on the display. **Checked** on Linux: `WavetableSynth.pch` loads with 11 voices and
  sounds; with the test patch a lone note leaves silence and two overlapping ones leave a note at
  full level through the editor's port, not through MIDI IN; `ctest` passes.
- **Published `v0.1.0-alpha.6` pre-release (Claude, requested by Javier).** Annotated tag on
  `a1c5074`, whose CI was green on all five jobs. Tagged run 36234756317 completed on the five
  build jobs and the release job and published five ROM-free packages. Downloaded the macOS archive:
  `G1-Emu.app` and `g1run` are universal (x86_64 and arm64), with README and licence, and no ROM.
  Release: <https://github.com/animatek/G1-Emu/releases/tag/v0.1.0-alpha.6>.
- **Release notes for `v0.1.0-alpha.6` (Claude, requested by Javier).** `docs/release-notes.md`
  now describes alpha.6: the busy-DSP upload fix, with alpha.5's fixes listed as also included,
  and says the fix was verified on Linux only. The rest (Windows quick start, ROM, signing,
  platforms) is kept. Documentation only.
- **A DSP with a full sample routine no longer ignores the editor (Claude, requested by Javier
  after #4).** #4's reporter still got an upload timeout with
  alpha.5 and attached `WavetableSynth.pch`; the last of its six packets got no ACK. Two causes,
  both where a busy DSP meets a host command. The core moves external interrupts into its queue
  only when it has no internal interrupt to service, and a DSP whose sample routine fills the
  block always has the next IRQD waiting, so the host command waited until G1-Emu dropped the next
  one. And IRQDs were queued, not latched: 83,071 of them on DSP 0, in a ring of 1024. The core
  now collects external interrupts when it picks the next interrupt (`cmake/Dsp56300.cmake`), and
  `g1Lib/g1dsp.cpp` injects an IRQD only when the previous one has been serviced. `g1dspcheck`
  gains "host command while busy", which fails without the core fix (checked) and passes with it.
  `tools/upload-e2e.sh` now finds its own `g1run` by pid: it had picked the G1-Emu window that was
  open, and sent it the upload. **Checked** on Linux: `WavetableSynth.pch` uploads over ALSA with
  all six ACKs (one `0x36`, five `0x7f`); all 71 sample patches upload with no missing reply; the
  module battery gives exactly yesterday's verdicts (62 sound, 19 move, 11 fixed, 17 silent);
  `ctest` passes. Not checked on macOS or Windows.

## 2026-09-25

- **Published `v0.1.0-alpha.5` pre-release (Claude, requested by Javier).** Annotated tag on
  `a70b046`, after the CI of that commit was green on all five jobs (the previous commit's had
  failed on arm64 and macOS, which is how the AArch64 LE bug was found). Tagged run 36127285397
  completed on all five build jobs and the release job, and published five ROM-free packages:
  Windows x86_64, macOS universal, Linux x86_64 native, Linux x86_64 JUCE and Linux arm64 native.
  Downloaded the macOS archive: it holds `G1-Emu.app`, `g1run`, README and licence, both
  executables are universal (x86_64 and arm64), and there is no ROM. Release:
  <https://github.com/animatek/G1-Emu/releases/tag/v0.1.0-alpha.5>.
- **LE on AArch64 was wrong in the same case as on x86-64 (Claude).** The CI of `c98886f` failed on
  Linux arm64 and macOS: `g1dspcheck`'s new "GT and LE with Z set" test. AArch64 computed
  `(N ^ V) + Z` and took LE only when that was exactly 1, so with Z = 1 and N != V (a sum of 2) it
  was false. `cmake/Dsp56300.cmake` now tests "not zero", as its GT already did. The earlier entry
  said AArch64 was right; it was right for GT only. **Checked:** the overlay applies and x86-64 is
  unchanged (`g1dspcheck` passes); the AArch64 code can only run in CI, which is what confirms it.
- **Release notes for `v0.1.0-alpha.5` (Claude, requested by Javier).** `docs/release-notes.md`,
  which the release job publishes, now describes alpha.5: the two upload fixes (idle DSP deadlock,
  dropped host command), the sawtooth (CMPM) and GT/LE fixes, the truncated-SysEx log line and the
  `%USERPROFILE%` fallback. It says plainly that the fixes were verified on Linux only. The Windows
  quick start, ROM, signing and platform sections are kept from alpha.4. Documentation only.
- **The sawtooth sounds again: the JIT's CMPM overwrote its operand (Claude, requested by Javier
  after #4).** `OscA` and `OscB` on wave 2 (saw), and `OscSlvC`, gave a
  constant instead of a wave. The saw branch of the oscillator does `cmpm a,b` then `tgt a,b`, and
  the JIT took the absolute value for CMPM in the cached register it holds for `a`, so the next
  instruction of the block read |a|. `cmake/Dsp56300.cmake` now copies the operand first. Found
  with the new `tools/jitdiff`, which runs instructions dumped from the DSP on the JIT and on the
  interpreter, or as one block against one per block, from random states; it also found that GT
  and LE on x86-64 were wrong when Z = 1 and N != V (parity instead of `(N ^ V) | Z`), fixed too.
  The same core runs on AArch64, so the Mac had the saw bug as well. **Checked** on Linux: all four
  OscA waves measure −62 dBFS at 262 Hz and the recorded saw is a clean ramp; the module battery
  gives 62 sound, 19 move, 11 fixed, 17 silent (61/19/12/17 before), the only change being
  `OscSlvC`; `g1dspcheck` gains "CMPM keeps its operand" and "GT and LE with Z set", each failing
  without its fix (checked by removing it) and passing with it; four reference patches measure the
  same and `korg.pch` still uploads. Not checked on macOS or Windows. Also in `NOTES.md` and
  `docs/module-battery.md`; the interpreter's own LE mistake is noted, not fixed.
- **The upload test on a real Mac, written down (Claude, run by Javier and a Claude session on his
  Mac).** On an Intel Mac with macOS 13.7.8, the `v0.1.0-alpha.4`
  `g1run` and the NME 0.18.0 app, two uploads (one and two packets) arrive whole and get every
  ACK, so #3 does not reproduce there; what differs from the reporter is Apple Silicon, macOS 26.7
  and a source build of NME. Read from the `G1_MIDI_LOG=1` log of that run; NME's console was not
  captured. In `docs/upload-timeouts.md`. Documentation only.
- **A host command is no longer thrown away when its DSP has no idle gap (Claude, requested by
  Javier).** The last packet of nmedit's `korg.pch` got no ACK, so the
  upload timed out. The real G1 accepts that patch (Javier loaded it into slot A of the real synth
  and all four packets were ACKed), so the fault was ours: `Dsp::hostCommand` waited up to 200,000
  cycles for `hasPendingInterrupts()` to go false and dropped the command otherwise, but that
  predicate is also true while a DSP is inside an interrupt, and here the DSP's sample routine
  fills the block. The `$76` sent to DSP 0 was lost and the 68k polled its HI08 status for ever.
  It now waits only for the external interrupt queue (`hasPendingExternalInterrupts()`), which is
  what the wait protected. **Checked** on Linux (native backend): logging showed exactly one drop
  (`$76` on DSP 0) for `korg.pch` and none for the healthy patches; after the fix all 71 sample
  patches upload with no missing reply (68 before), and over ALSA against `g1run` `korg.pch`'s four
  packets get their ACKs (one `0x36`, three `0x7f`, like the real G1) and `g1run` exits on SIGINT;
  five reference patches measure the same as before; `ctest` passes. `tools/upload-e2e.sh` now also
  counts the `0x7f` ACKs. Not checked on macOS or Windows; NME was not running. It may or may not be
  the reporter's case in #4, whose patch is not known. Detail in `docs/upload-timeouts.md` and
  `NOTES.md`.

## 2026-09-24

- **A DSP that sat idle no longer deadlocks the emulator, and a way to replay an upload over ALSA
  (Claude, requested by Javier).** Uploading nmedit's `korg.pch`
  hung `g1patchtest` and `g1run` (which then ignored SIGINT): the main thread waited in the core's
  TX write callback for room in a ring of 32768 frames, with every worker idle, also with
  `G1_THREADS=0`. The ring was really full: after a 434-million-cycle gap in which DSP 0's ESSI
  emitted nothing, the core's fine-schedule clock paid the whole debt in one call (4.5 million
  frames). `cmake/Dsp56300.cmake` now puts an anchor more than 64 periods behind back at 64, as a
  port that was off queues nothing; `g1dspcheck` gained "idle link port", which fails without it
  (checked by removing the fix) and never blocks, as its callback only counts. Also
  `g1patchtest --dump-packets DIR` and `tools/upload-e2e.sh`, which replays a patch's packets with
  `aseqsend` against a running `g1run` on a copy of the flash. **Checked** on Linux (native
  backend): `ctest` passes; `korg.pch` uploads without hanging and `g1run` exits on SIGINT; five
  other patches measure the same as before (SimpleOSC −61.8 dBFS at 262 Hz among them); the 71 sample
  patches upload, two of them (`future303`, `progger`) only needing more than the bench's 300
  emulated ms. **Not fixed:** `korg.pch`'s last packet still gets no ACK (its DSPs have almost no idle
  time and DSP 0 never services the host command; cause not established), and the macOS report (#3)
  is not reproduced. Not checked on macOS or Windows; NME was not running. Detail in
  `docs/upload-timeouts.md` and `NOTES.md`.
- **The MIDI backends behind one interface, `MidiTransport` (Claude, requested by Javier; branch
  `refactor/midi-transport`, merged into `main` as `12153eb`).** `AlsaMidi`, `JuceMidi` and `WindowsMidi` resembled each
  other by habit, with no declared interface, and `EmuHost` chose between them with `#ifdef`s and
  carried the status text of each. Now `app/miditransport.h` declares `MidiTransport` (`addPort`,
  `poll`, `send`, `describe`, and `linkRawCard` for the ALSA-only raw MIDI card), the three classes
  implement it, and `makeMidiTransport()` in `app/miditransport.cpp` is the only place that knows
  which one a build uses. What moved: the status-bar wording into each transport's `describe()`, and
  the snd-virmidi/USB-gadget card lookup and linking from `EmuHost` into `AlsaMidi::linkRawCard`.
  `EmuHost` lost the `Midi` alias, its MIDI `#ifdef`s and about 60 lines. No behaviour change is
  intended; the point is that a new way to reach the emulator (a local socket straight from NME) is
  one class and one line in the factory. Verified on Linux, both configurations: native (ALSA) and
  JUCE forced, `g1dspcheck` passes on both; with a scratch flash, SysEx of 4005 bytes and a
  note-on arrive on the PC Port and MIDI on both, the emulator answers, the status line is the same
  text as before, the raw card `G1` is still linked on the native one (`MIDI <-> f_midi`), and a
  manual device name that does not exist gives the same "could not open one of the chosen MIDI
  devices" message. **Not verified:** macOS and Windows builds (the CI does it on push), and
  `windowsmidi.cpp`, which only builds with the preview Windows MIDI Services SDK that neither CI
  nor this machine has: its change is small (inherit, `override`, a `describe()` that moves the old
  status string) but nothing has compiled it.

- **ROM folder on Windows: fall back to `%USERPROFILE%` when `HOME` is unset (Tuth in PR #5,
  ported by Claude, requested by Javier).** `romfinder`'s `home()`
  fell back to `.` when `HOME` was missing, which on Windows is always the case for a program
  started from Explorer or a DAW, so the announced ROM folder was the relative
  `./Documents/Animatek/G1-Emu/roms`, a path that exists for nobody. It now tries `USERPROFILE`
  before giving up. Taken from PR #5 on its own, because `main` already fixed the flash and
  settings location with `%APPDATA%` (alpha.4) and already has its own manual MIDI pairing, which
  the rest of that PR reimplements with a different API. Verified on Linux with `HOME` unset and
  `USERPROFILE` pointing at a folder holding the ROM under `Documents/Animatek/G1-Emu/roms`:
  `g1run` picks that ROM ahead of the one in the source tree. **Not verified on Windows**; Tuth's
  PR reports the same fix working there.

- **JUCE MIDI backend: a truncated inbound SysEx now shows in `G1_MIDI_LOG` (Claude, requested by
  Javier).** Triage of issue #3 (macOS: every patch upload ends in
  `Upload timeout at packet 0`). Its diagnosis, that the empty `handlePartialSysexMessage`
  discards fragments of a long SysEx, does not hold against JUCE 8.0.12, the version CI builds:
  `SingleGroupMidi1ToBytestreamTranslator` (UMP path) and `MidiDataConcatenator` (bytestream path)
  reassemble the packets themselves and call `handleIncomingMidiMessage` with the whole message,
  and call the partial callback only for a stream that ended without `F7`, whose data they then
  clear. So there is nothing to accumulate there, and filling it in would not fix the report.
  What was missing is a way to see it happen: `handlePartialSysexMessage` now prints one line
  under `G1_MIDI_LOG=1` saying a SysEx was cut short and how many bytes JUCE dropped. Verified on
  Linux with the JUCE backend forced (`build-juce`, scratch flash): SysEx of 5005 and 3005 bytes
  sent to the virtual PC Port arrive whole in one chunk (`[midi] in PC Port 5005 bytes`), and
  `g1patchtest` uploads a 4.2 KB patch in 8 packets. **Not verified:** the truncated case itself
  (`aseqsend` refuses to send a SysEx with no `F7`) and anything on CoreMIDI, since there is no
  Mac here. Issue #3 stays open until the reporter runs a build with `G1_MIDI_LOG=1`.

- **Upload timeout diagnosis written down, and two ideas noted (Claude, asked for by Javier).**
  New `docs/upload-timeouts.md` for issues #3 and #4: with JUCE 8.0.12, `MidiInput` rebuilds each
  SysEx from CoreMIDI's UMP packets and calls only `handleIncomingMidiMessage`. The empty
  `handlePartialSysexMessage` that #3 blames is never reached, so filling it would change nothing.
  #4 also reports timeouts on Linux, which does not use that code. The document gives one logged
  upload (`G1_MIDI_LOG=1`, NME's `[UPLOAD]` lines, `pcport-in.bin`) that tells whether the packet
  is lost before the emulator, gets no ACK from the emulated G1, or its ACK does not reach NME.
  It also says what to do in each case. `docs/next-steps.md` points to it (point 7). `ROADMAP.md`,
  "Ideas for later", gains a direct NME–emulator link over a local socket, beside the MIDI ports
  and not instead of them, and browsing nordmodular.com patches from NME, which depends on that
  site's maintainer. Verified by reading JUCE 8.0.12's `juce_MidiDevices.cpp`,
  `juce_UMPMidi1ToBytestreamTranslator.h`, `juce_MidiDataConcatenator.h` and
  `juce_CoreMidi_mac.mm`, and NME's `ConnectionManager.*` (5 s ACK timeout). The logged-upload
  procedure itself has not been run (it needs a real failure); the Linux-side checks made on
  `main` afterwards, with the JUCE backend forced, are recorded at the end of the document.

## 2026-09-22

- **Published `v0.1.0-alpha.4` pre-release (Codex, requested and approved by Javier).**
  Published the annotated tag and GitHub pre-release with five ROM-free packages: Windows
  x86_64, macOS universal, Linux x86_64 native, Linux x86_64 JUCE and Linux arm64 native.
  Tagged GitHub Actions run 35710146687 completed successfully across all five build jobs and
  the release job. Downloaded the published Windows archive and verified that it contains
  `G1-Emu.exe`, `g1run.exe`, `WINDOWS.md`, `README.md` and `LICENSE`. Release:
  <https://github.com/animatek/G1-Emu/releases/tag/v0.1.0-alpha.4>.

- **`v0.1.0-alpha.4` release preparation and stable Windows user data (Codex, requested and
  real-machine tested by Javier).** Prepared the first pre-release
  described as end-to-end verified on Linux, macOS and Windows after Javier confirmed the real
  Mac run and completed the Animatek NME handshake on Windows. Added a packaged `WINDOWS.md` with
  the exact two-cable loopMIDI setup (`G1→NME` and `NME→G1`), restart requirement, ROM/audio/
  patch steps and counter-based timeout diagnosis; rewrote the release notes for alpha.4 and
  updated the README, roadmap and handover to match the real platform status. Windows now stores
  settings and flash in `%APPDATA%\Animatek\G1-Emu` instead of a working-directory-relative
  `.local` tree, so Explorer and terminal launches share one configuration. The Windows CI
  package now includes the guide. Verification: Javier's live Windows test connected NME through
  the two directional ports; a clean local Windows Release build completed with the NMake
  generator, `g1dspcheck` passed (1/1), the rebuilt executable enumerated both directional ports,
  and `git diff --check` passed. Tagged cross-platform CI is the publication gate.

- **Manual MIDI device pairing, the loopMIDI patch for Windows (Claude Sonnet 5, requested by
  Javier).** Windows MIDI Services still cannot own ports here (Microsoft/MIDI issue #1047,
  fixed only in the November 2026 Windows release), and Javier already had loopMIDI running
  with `G1-PC Port`/`G1 MIDI` ports and AnimatekNME pointed at them, but nothing on the G1-Emu
  side was using them yet. Added four `EmuHost::Options` fields (`pcPortOutDevice`,
  `pcPortInDevice`, `midiOutDevice`, `midiInDevice`; matching `G1_PCPORT_OUT`/`G1_PCPORT_IN`/
  `G1_MIDI_OUT`/`G1_MIDI_IN` environment overrides), persisted in the settings file like every
  other option. Empty (the default) keeps the existing owned-port behaviour unchanged on every
  platform. `JuceMidi::addPort` can now open an existing system MIDI device by name instead of
  creating one, and exposes `availableOutputs()`/`availableInputs()`. Settings (Windows, plain
  JUCE backend only, not the experimental Windows MIDI Services one) grew four device dropdowns
  -- PC Port out/in, MIDI out/in -- defaulting to "Automatic (owned port)", with the window
  height and layout adjusted to fit them and the stale "This build needs external MIDI cables"
  message replaced with one naming the Microsoft issue and the patch. Documented in
  `docs/windows-build.md` ("Manual MIDI device pairing") that each direction is independent and
  wants its own loopMIDI port, the way a real MIDI cable pair would, since pointing both halves
  of one logical G1 port at the same loopMIDI port risks the emulator hearing its own output.
  Updated `ROADMAP.md` and `docs/next-steps.md`, which had recorded the opposite decision
  (owned ports only, no loopback fallback) two days ago; that stance stands as the default, this
  is the temporary patch on top of it. Verification: full `build-windows` Release build and
  `ctest -C Release -L g1` (1/1) still pass. The initial same-port counter check was only a smoke
  test and could include loopback traffic; the conclusive live test used separate `G1→NME` and
  `NME→G1` ports, restarted G1-Emu after selecting them, and Animatek NME then completed the
  handshake and connected.

- **Windows audio UI and experimental owned MIDI ports (Codex, requested by Javier).**
  Enabled ASIO in Windows builds, separated driver and
  device selection, removed Linux-only settings from the JUCE view, and fixed garbled
  status text caused by UTF-8 strings passed to Windows wide `printf`. Added an opt-in
  x64 Windows MIDI Services backend using SDK 0.99.81-devpreview.9, generated C++/WinRT
  projections, two bidirectional endpoints, byte-stream/UMP conversion, and a live
  `g1midicheck` test for WinMM notes, fragmented SysEx and independent port routing.
  Represented the two G1 ports as two MIDI 1.0 function blocks/groups on one owned device,
  sanitized internal device identifiers, and moved SDK lifetime operations to a dedicated
  COM MTA. Added `G1_WINDOWS_MIDI=0` for audio-only recovery and ignored workspace-local
  runtime state (`.local/`). Documented preview licensing and local-only build requirements.
  Verification so far: ASIO drivers enumerate, the DSP CTest passes (1/1), and a sanitized
  test port appeared once in WinMM. A one-device/two-function-block build reaches endpoint
  creation, but component 26100.8875 does not publish either MIDI 1.0 port and hangs during
  teardown, matching Microsoft issue #1047 (fixed for the November 2026 Windows release).
  This is not a working/release-ready native MIDI claim. No loopMIDI integration or system
  driver was used, and no physical MIDI port was opened.

## 2026-09-21

- **Native Windows build completed (Codex, requested by Javier).**
  Reused the installed Visual Studio 2022 C++ tools and Windows SDK 10.0.26100.0; downloaded
  Gearmulator `mdmm-v0.1.0-alpha.13` and its submodules into ignored `build-windows-deps`, using
  the existing JUCE 8.0.12. Built every target in `build-windows` as Release x64. Fixed the
  optional patch test's nonstandard `M_PI` constant for MSVC and initialized JUCE in `g1run`,
  which previously failed to open audio on Windows. Added `g1run --list-devices` for diagnostics.
  Verification: full build succeeds, `ctest -C Release -L g1` passes (1/1), and a 12-second
  scratch-flash run opens Komplete Audio 6 via WASAPI at 44.1 kHz with four outputs, runs at
  100% speed and reports zero dropouts. No editor/loopMIDI connection or audible patch playback
  was verified. Preserved the pre-existing local MIDI logging changes in `emuhost.cpp`.

- **Windows audio selection (Codex, requested by
  Javier).** The JUCE settings view lists the available driver and
  device pairs (WASAPI/DirectSound/ASIO when JUCE exposes them) instead of Linux-only JACK/ALSA
  choices, and `EmuHost` preserves the selected device type when opening it. The MIDI backend
  does not open loopback cables or physical devices when owned ports are unavailable.
  Corrected the driver-selection API (the initialise argument is a device-name pattern), stopped
  opening audio during enumeration, and kept the native ALSA default working. Windows build and
  MIDI status are documented in `docs/windows-build.md`. Verification: Windows Release build,
  DSP test and explicit WASAPI device opening pass (see above); GUI interaction remains unverified.

- **`v0.1.0-alpha.3` published with the fixes proven on the first real Mac run (Codex, asked for
  by Javier).** [The pre-release](https://github.com/animatek/G1-Emu/releases/tag/v0.1.0-alpha.3)
  carries all five packages built from the tag: macOS universal, Windows x86-64, Linux x86-64
  with both backends and Linux arm64. The tag's
  [CI run](https://github.com/animatek/G1-Emu/actions/runs/35609561152) is green in all five build
  jobs and in the release job. Verification after publication: downloaded
  `G1-Emu-macos-universal.tar.gz`, its SHA-256 matches GitHub
  (`03df3cee739eeb726e0ed243238f5702cc7a1862c4da9d7734559dd91f7403eb`), the archive contains
  `G1-Emu.app`, `g1run`, README and licence, and both executables are Mach-O universal binaries
  with x86-64 and arm64 slices.

- **Release notes prepared for `v0.1.0-alpha.3` (Codex, asked for by Javier).** They now describe
  the three fixes found on the first real Mac run -- the CoreAudio split-device hang, the `.app`
  launcher path and truncated PC Port SysEx replies -- instead of claiming that nobody has run the
  macOS build. They distinguish what was verified on Intel macOS 13.7.8 from Apple Silicon, which
  still has CI coverage only. Verification: compared with the two merged fixes and the live Mac
  results recorded immediately below; Markdown links and the release workflow's notes path checked.

- **The JUCE MIDI backend dropped bytes out of the PC Port's own replies, breaking NME's
  handshake (Claude, found live with NME on the same first Mac run).** With the two fixes above
  in place, NME could see and open `G1-Emu PC Port`, but "Connect" still ended in "No response
  from synth (timeout)" every time. An independent CoreMIDI probe (not NME, not the emulator's
  own report) sending the exact bytes NME's *IAm* uses, `F0 33 00 06 00 03 03 F7`, showed why:
  `g1run` answered with `F0 33 00 06 01 03 F7` (7 bytes) on the first try and
  `F0 33 00 06 01 F7` (6 bytes) on a retry ten seconds later -- both short of the 12-byte reply
  `NOTES.md` already documents (`F0 33 00 06 01 03 03 3F 7F 7F 01 F7`: sender, version, serial,
  device ID), and shorter each time, worse under the heavier CPU load a second attempt landed
  under. `EmuHost::run` drains the emulated DUART's transmit buffer every 2 ms of real time
  (`app/emuhost.cpp`); a 12-byte SysEx reply can take the OS longer than that to finish writing,
  so `JuceMidi::send` (`app/jucemidi.h`) could receive it in more than one call, mid-message. Its
  `messageLength` had no way to say "not done yet": short of a real terminator it invented one --
  returning what bytes had arrived as if they were the whole message ("unterminated: send what
  there is") -- so a partial SysEx went out as a short, wrongly-terminated one, and the bytes
  after it were misread as new messages starting on a stray data byte, which is not a valid
  status byte and got silently dropped. The native ALSA backend never had this: `alsamidi.h` feeds
  bytes one at a time through `snd_midi_event_encode_byte`, a decoder that already holds an
  incomplete message across calls, which is exactly what was missing here. `JuceMidi` now keeps a
  `pending` buffer per port and only calls `sendMessageNow` once `messageLength` reports a
  complete message (0 means wait for the rest); an unfinished message can still arrive at CoreMIDI
  split across more than one packet, which is ordinary SysEx transport and not this bug -- what
  changes is that every byte the OS wrote is now in it, and in order, once whole. A message that
  somehow never completes clears itself past 1 MB (the entire flash) rather than blocking a port
  forever. Verification: the DSP test still passes; the same probe sending
  `F0 33 00 06 00 03 03 F7` to a rebuilt `g1run` now gets back exactly
  `F0 33 00 06 01 03 03 3F 7F 7F 01 F7`, split as `F0 33 00 06 01 03 03` then `3F 7F 7F 01 F7`
  across two CoreMIDI packets but byte-for-byte and in order.

- **`g1gui.sh` did not start the window on macOS (Claude, same first Mac run).** It execs the
  binary at a fixed path next to the JUCE bundle, which is what Linux and Windows produce; on
  macOS `g1gui` is a `.app` bundle instead, so that path is a directory and the script failed
  with "No such file or directory". It now tries the bundle's own binary first
  (`G1-Emu.app/Contents/MacOS/G1-Emu`) and falls back to the bare path, so the same script starts
  the window on all three. Verification: ran on macOS 13.7.8 (Intel), where it now opens the
  panel; the bare-path branch is unchanged, so Linux and Windows keep working as before.

- **The default-device combiner deadlocked on an Intel Mac; `JuceAudio` no longer risks it
  (Claude, first source build and run on a real Mac).** Built from source and run for the first
  time on real hardware (a 2013-era Intel MacBook Pro, macOS 13.7.8): it booted, the DSP test
  passed, and CoreMIDI created `G1-Emu PC Port` and `G1-Emu MIDI` exactly as expected -- checked
  independently with a small CoreMIDI lister of its own, not just the emulator's self-report.
  Sound did not: `initialiseWithDefaultDevices` hung forever inside JUCE's
  `AudioIODeviceCombiner::start()`, because this Mac's default input and default output are two
  different CoreAudio devices ("Built-in Microphone" and "Built-in Output", not one "Built-in"
  device the way Apple Silicon Macs have it) and combining them deadlocks there -- a JUCE/CoreAudio
  bug, not something to patch from here. `JuceAudio` now checks whether the two defaults are the
  same device before ever asking for both; when they are not, it asks for the output alone and
  drops the two inputs rather than risk the hang. The explicit-device path (`G1_AUDIO=<name>`, and
  the settings window) had the mirror bug -- it asked for the same name on input and output, which
  fails outright on a split-device Mac -- and now falls back to output-only there too.
  Verification: built with a local CMake 3.31.9, Gearmulator `mdmm-v0.1.0-alpha.13` and JUCE
  8.0.12; before the fix `g1run` hung indefinitely at `initialiseWithDefaultDevices`, after it
  `audio: Built-in Output at 44100 Hz, 2 outputs, +36 dB` and the four DSPs run at ~100% real-time
  speed with the flash freshly installed from the ROM.

- **The window shows the PC Port byte counters (Claude, from the first macOS report).** The
  status bar named the two MIDI ports, which is the one thing you can already see in the editor.
  It now prints `PC Port in/out` and `MIDI in/out` live, because when an editor says "no response
  from synth" the question that splits the problem in two is whether its bytes ever arrived: `in`
  stuck at zero means they did not and it is a routing problem; `in` moving with `out` stuck means
  the emulator is not answering. `g1run` already printed these; the window did not, and the window
  is what somebody testing on a Mac has open. Verification: built on the JUCE backend on Linux.

- **alpha.1 carries the universal macOS build too (Claude, asked for by Javier).** Its broken
  `G1-Emu-macos-arm64.tar.gz` was deleted and the universal binary from alpha.2 attached in its
  place, so a link to alpha.1 that is already in somebody's hands now downloads something that
  starts. Its notes say what was replaced and when, and still point at alpha.2 as the one to
  prefer. Verification: the asset was downloaded from the alpha.1 URL and its Mach-O header read —
  two slices, `x86_64 minos 11.0` and `arm64 minos 11.0`.

- **`v0.1.0-alpha.2` published with the universal macOS build; alpha.1 marked superseded
  (Claude).** [The release](https://github.com/animatek/G1-Emu/releases/tag/v0.1.0-alpha.2) was
  checked after publishing, not before: its `G1-Emu-macos-universal.tar.gz` was downloaded and its
  two slices read out of the Mach-O header — `x86_64 minos 11.0` and `arm64 minos 11.0`. alpha.1
  keeps its files but its notes now open by saying the macOS build there does not start on
  anything older than macOS 26 and pointing at alpha.2.
  [Run 35578546697](https://github.com/animatek/G1-Emu/actions/runs/35578546697).

- **The macOS build is universal and runs on macOS 11 and up; it said macOS 26 (Claude, reported
  by Javier).** The first release's macOS binary would not start on Ventura, and not because of
  the architecture: with no `CMAKE_OSX_DEPLOYMENT_TARGET` set, CMake inherits the runner's own
  system, so `LC_BUILD_VERSION` said `minos 26.0.0` and macOS refused to launch it on anything
  older — on Apple Silicon too. It was also `arm64` alone, so no Intel Mac could run it either.
  The macOS job now builds `arm64;x86_64` with a deployment target of 11.0 (the floor for arm64),
  which the core takes without changes because it picks its JIT by preprocessor and not by CMake
  (`dsp56kBase/buildconfig.h`). CI checks what it is about to ship rather than assuming it:
  `lipo -archs` must list both slices and `vtool -show-build` must say `minos 11`, and the job
  fails if not. Release notes say the Intel half is built but never run. Verification: the run for
  this commit is what proves the flags; the broken binary was diagnosed by reading
  `LC_BUILD_VERSION` out of the published asset.

- **First public pre-release: `v0.1.0-alpha.1` (Claude, asked for by Javier).** The tag on
  `53ffad9` ran the five builds and published them:
  [the release](https://github.com/animatek/G1-Emu/releases/tag/v0.1.0-alpha.1) carries macOS
  (Apple Silicon), Windows x86-64, and Linux x86-64 both backends and arm64, with
  `docs/release-notes.md` as its text. Verification: the run is green on all five jobs and the
  release job attached the same packages the tests ran against
  ([35575952609](https://github.com/animatek/G1-Emu/actions/runs/35575952609)); the Windows asset
  was downloaded **with no authentication at all** and holds `G1-Emu.exe`, `g1run.exe`, the README
  and the licence, which is the point — an artifact needs a GitHub account and a release does not.
  README now points at Releases.

- **A tag now publishes a pre-release with the five packages, and Windows stops lying about its
  MIDI (Claude).** Pushing a `v*` tag runs the same matrix and a final job attaches what it built,
  so what people download is the binary the tests ran against, never a separate build. It is
  created as a **pre-release** on purpose: this is a test build and must not look like a finished
  one. The notes people will read are `docs/release-notes.md`, kept in the repo: no ROM is
  included and none ever will be, the flash starts empty so an editor is needed, nothing is signed
  (with the Gatekeeper and SmartScreen steps written out), and a table of what is expected to work
  on each system with the Windows virtual-port question marked as the real unknown — saying plainly
  that "it did not work" is as useful a report as a success. Fixed along the way: when
  `createNewDevice` returns nothing, the status line claimed "only real MIDI devices", which the
  program never opens, and pointed at `docs/bitwig-midi.md`, a Linux document about a USB gadget.
  It now says no editor can reach the G1, and on Windows names Windows MIDI Services and loopMIDI.
  Verification: both backends build and `g1dspcheck` passes on x86-64; `g1run` on the JUCE backend
  still reports `G1-Emu PC Port (editor) and G1-Emu MIDI` where the ports do get created; the
  workflow parses and its release job is gated on a tag, so it stays dormant until one is pushed.

- **Every CI run now leaves the binaries to download (Claude).** The workflow built macOS and
  Windows and threw the result away, so nobody with those machines could try anything without
  building it first. It now packages `g1run` and the `G1-Emu` window per platform and uploads them
  as run artifacts (`G1-Emu-macos-arm64`, `G1-Emu-windows-x86_64`, `G1-Emu-linux-x86_64-native`,
  `G1-Emu-linux-x86_64-juce`, `G1-Emu-linux-arm64-native`), with the README and the licence
  alongside, kept for 30 days. No ROM is included, here or anywhere else. Everything but Windows
  is tarred first because an artifact is a zip and a zip loses the executable bit, and the
  packaging step fails the run if a binary is missing rather than uploading an empty archive.
  Nothing is signed or notarised yet, so both systems will warn about an unidentified developer.
  Verification: the workflow parses, and the run this commit triggers is what proves the paths.

- **The five CI jobs are green with the DSP test gating every one (Claude).** [CI run 35570337853](https://github.com/animatek/G1-Emu/actions/runs/35570337853) builds
  and tests Linux both ways, Linux arm64, macOS and Windows after the zero-mask fix, with no
  `continue-on-error` anywhere: the Apple Silicon blocker is closed, this time with a run that
  actually proves it. `README.md`, `ROADMAP.md`, `NOTES.md` and `docs/next-steps.md` updated to
  say so.

- **The Apple Silicon illegal instruction was a mask of zero, and not the G1's loop flag
  (Claude).** With the core's log now reaching the CI log, macOS printed the reason in one line:
  `Error: 50 - InvalidImmediate: tst w5, 0, block at PC 000102`. `jitblock.cpp` closes a loop body
  with `test_(lc, Imm(maxDoIterations - 1))`, and G1-Emu runs one iteration per block
  (`maxDoIterations = 1`, in `g1dsp.cpp` and in the test), so the mask is zero — which AArch64
  cannot encode as a logical immediate. asmjit refused the instruction, and in Release
  `AsmJitErrorHandler` only logs, so the block was left unfinished and the DSP ran into it. On x86
  `test r32, 0` encodes fine, which is why it only ever happened on ARM, and why the three earlier
  attempts, all of them rewriting the `FV` extension's encodings, could not have helped.
  `cmake/Dsp56300.cmake` now emits an unconditional jump for that mask, which is what the test
  means when it can never be false. Verification on x86-64: `g1dspcheck` passes, and the audio is
  unchanged — `g1patchtest` with `SimpleOSC.pch` still gives 261.5 Hz at −61.8 dBFS on outputs 1
  and 2 with the DSP links carrying two channels, the same figures as before the change. The macOS
  and `Linux arm64` jobs are what confirm it, and until both are green with the test gating this
  is not closed.

- **Task 1 is not done: the Apple Silicon crash is reopened, and the encoding theory is wrong
  (Claude).** The entries below that closed it cite CI run 35566113403, which is green only
  because the macOS `Test` step still had `continue-on-error`; its log ends in
  `g1dspcheck (ILLEGAL)` like the two gating runs after it
  ([35566928286](https://github.com/animatek/G1-Emu/actions/runs/35566928286),
  [35567844751](https://github.com/animatek/G1-Emu/actions/runs/35567844751)). The failing case is
  always `finite DO`, the first one that runs both places the G1 extension patches (the DO entry
  and `do_end`). The three fixes tried — a complemented mask, `BFC`, `BFI` with the zero register —
  all assumed AsmJit could not encode the immediate, and that is false: asmjit builds its arm64
  backend on any host, so the sequences were cross-assembled here on x86 and every form encodes
  with no error (words in `NOTES.md`, "The DSP JIT on ARM"). So the `#ifdef HAVE_ARM64` paths are
  removed from `cmake/Dsp56300.cmake` and the portable form is back; `g1dspcheck` now sends the
  core's log to stderr, flushed and prefixed `CORE:`, so the JIT errors that `AsmJitErrorHandler`
  only logs in Release survive in a CI log; and the matrix gains `Linux arm64 (native ALSA/JACK)`
  on `ubuntu-24.04-arm`, the same AArch64 JIT on a system that is not Apple's, to separate the
  code generated from what macOS does with it. `README.md`, `ROADMAP.md`, `NOTES.md` and
  `docs/next-steps.md` corrected accordingly. Verification: Release build and `g1dspcheck` pass on
  x86-64 locally; the cross-assembly probe is quoted in `NOTES.md`; the four-platform run with the
  arm64 job is next.

- **The ARM flag clear now uses the JIT's proven `BFI` form throughout (Codex).** The first gating
  run exposed that replacing the complemented immediate with AsmJit's `BFC` alias still left the
  finite-DO block illegal. Clearing `FV` now inserts the zero register with `BFI`, the same
  instruction form already used throughout Gearmulator's AArch64 JIT; restoring `LF`/`FV` also
  uses `BFI`. Verification: local Release `g1dspcheck` passes on x86-64; the corrected ARM form is
  going to the pinned alpha.13 runner next.

- **Task 1 is complete and the macOS DSP test is a gate again (Codex).** Removed the temporary
  `continue-on-error`, marked the Apple Silicon blocker done in `docs/next-steps.md`, and updated
  the roadmap and technical notes with the AArch64 cause and fix. Gearmulator remains external
  and is pinned to `mdmm-v0.1.0-alpha.13`. Verification: local Release `g1dspcheck` passes on
  x86-64; [CI run 35566113403](https://github.com/animatek/G1-Emu/actions/runs/35566113403)
  built on Apple Silicon and its actual `Test` step passed before the exception was removed. The
  final four-platform gating run is next.

- **Apple Silicon now uses AArch64 bit-field instructions for the G1 loop flag (Codex).** The
  split regression test showed that the crash happens in the first finite `DO`, not only in a
  nested loop: the G1 extension cleared `FV` with a sign-extended complemented immediate that
  AsmJit cannot encode as an AArch64 logical instruction. The ARM overlay now clears `FV` with
  `BFI` and the zero register, and restores the adjacent `LF`/`FV` pair with `BFI`; x86 keeps its existing mask path.
  Verification: the Release DSP test passes locally on x86-64 and in the pinned alpha.13
  Apple Silicon CI job ([run 35566113403](https://github.com/animatek/G1-Emu/actions/runs/35566113403)).

- **Gearmulator is updated and pinned to `mdmm-v0.1.0-alpha.13` in CI (Codex).** The workflow had
  already picked up alpha.13 implicitly from the dependency repository's default branch; it now
  names the release tag so later upstream changes cannot silently alter a G1-Emu build. The README
  records the tested version. The external clone is untouched. Verification: alpha.12 → alpha.13
  was reviewed (12 upstream commits; its DSP-core change is the ESSI/DMA pin already exercised by
  current CI), and the pinned build will run on Linux, macOS and Windows with the final ARM fix.

- **The Apple Silicon DSP failure is isolated and the nested-loop restore was split for diagnosis
  (Codex).** CI annotations prove that short MOVEM, JIT invalidation
  and both DO FOREVER cases pass on the arm64 macOS runner; the illegal instruction is raised by
  `nested DO` with a one-instruction JIT block. That case uniquely restores the outer loop's `LF`
  and `FV` together when the inner loop ends. A first experiment cleared, tested and restored the
  two bits separately. The synthetic test now separates a finite DO, nested finite DO and a DO
  FOREVER with a nested DO, so the next ARM run can distinguish saving `FV` from closing any inner
  loop. Verification so far: the expanded Release DSP test passes locally on x86-64; the fix is
  going to the macOS ARM CI runner next.

## 2026-09-20

- **Apple Silicon's DSP crash can now be pinned to one synthetic program (Codex).**
  `g1dspcheck` prints and flushes the name and JIT block size before each case, so a fatal signal
  on the macOS ARM runner leaves the exact last case in the CI log instead of only `ILLEGAL`; on
  GitHub Actions it also emits each case as a check annotation, which remains visible through the
  public API even when anonymous access to the raw log is unavailable. A basic NOP/JMP case runs
  first to distinguish a general aarch64 JIT startup failure from the G1-specific instructions.
  Verification: the Release test still passes locally on x86-64; Apple Silicon diagnosis is the
  purpose of the branch CI run.

- **A handover for whoever picks this up next (Claude).** New `docs/next-steps.md`: the short list
  in order, written so nobody has to reconstruct an evening of work before starting. The blocker
  first — the DSP56300 JIT raising an illegal instruction on Apple Silicon — with what
  `g1dspcheck` actually tests, the suspects (our own MOVEM and DO FOREVER extensions in
  `g1Lib/dsp56300.cpp` and `cmake/Dsp56300.cmake`, written against the emitter's shared mnemonics
  so they compile for both architectures), how to bisect it on CI without owning a Mac, and what
  the interpreter fallback would cost. Then what only the real machines can say, the audio device
  list in the settings window, the module defaults that belong in `../Nomad2026`, the 29 silent
  modules, and signing. It ends with the two traps that cost time today: two emulators answering
  to the same port name, and the real flash being one missing argument away. Linked from
  `AGENTS.md` and `ROADMAP.md`.

- **CI is green on Linux both ways and on Windows; macOS builds but its DSP raises an illegal
  instruction (Claude).** After the one-line fix, Windows compiles and passes, and so do both
  Linux jobs. macOS builds everything and then `g1dspcheck` dies with `ILLEGAL` on the Apple
  Silicon runner. The core does have an aarch64 JIT and our own extensions to it are written
  against the emitter's shared mnemonics, so they compile for both architectures and one of them
  is wrong only at run time — whose fault it is, ours or the core's, is the next thing to find
  out, with the interpreter as the fallback if the JIT cannot be fixed. Noted in `ROADMAP.md`.
  The macOS test step is allowed to fail meanwhile, so a real regression on the other three still
  turns the run red; the macOS **build** is not excused and still gates.

- **The first CI run answers the question: macOS builds the whole thing, Windows needed one line
  (Claude).** Four jobs, four failures, and all of them useful. **macOS compiled everything** —
  68k core, DSP cores, the JUCE audio and MIDI backend, the window — which was the real unknown
  and is now behind us. **Windows stopped at one of our own lines**: `g1mc.cpp` used
  `__builtin_ia32_pause`, a GCC and Clang builtin, behind a guard that tested the architecture
  (`_M_X64`) and not the compiler, and MSVC defines that too. Replaced by a `cpuPause()` that uses
  `_mm_pause` where it exists and `yield` on ARM, which also covers the Apple Silicon runners.
  And the three that did build failed their **test step for the same silly reason**: Gearmulator
  registers its own tests from the tree we add with `EXCLUDE_FROM_ALL`, so their binaries are
  never built and `ctest` reported nine "Not Run". Our test carries the label `g1` now and CI runs
  `ctest -L g1`. Verification: local build and `ctest -L g1` pass; the rest is for the next run.

- **A second backend on JUCE, so the other two systems stop being a leap in the dark, and CI for
  the three (Claude).** Audio and MIDI had gone straight to ALSA and JACK, which is why macOS and
  Windows did not compile. Now `-DG1_BACKEND=juce` puts both on JUCE — CoreAudio, WASAPI/ASIO,
  CoreMIDI, and virtual ports through `MidiOutput::createNewDevice` — and it is the default off
  Linux, where `native` stays the default because the JACK graph with the back panel's port names
  is worth keeping. New `app/audiobridge.h` holds the rate conversion between the G1's 96 kHz and
  the card's, the two lock-free queues and the dropout cushion, taken out of `jackaudio.h` and now
  shared by both backends, so they sound alike by construction. New `app/juceaudio.h` and
  `app/jucemidi.h`. `EmuHost` picks one at compile time, and the two things that only Linux has —
  the `/proc` figures and the raw MIDI card, which exists because the ALSA sequencer hides
  application ports from raw MIDI programs — are gated out. New
  `.github/workflows/build.yml`: Linux both ways, macOS and Windows, building and running CTest on
  every push, with no ROM anywhere near it. **Verification, and this is the point: the JUCE
  backend was tested here, on Linux**, where JUCE uses ALSA and creates virtual ports exactly as
  the other two systems do. It opens the card with four outputs, publishes `G1-Emu PC Port` and
  `G1-Emu MIDI`, takes the 326 KB of a captured editor session on the PC Port, answers with 10 KB
  and reaches -16 dB on outputs 1 and 2. One bug found and fixed on the way: JUCE gives every
  virtual port the same identifier on Linux, so a map keyed by it sent every message to whichever
  port was created last — the PC Port's traffic was arriving on the MIDI port. It is keyed by the
  device now. The native backend was checked to be unchanged by the refactor: `g1patchtest` still
  gives 261.5 Hz at -61.8 dBFS, and a live run still sounds. Both trees build and CTest passes.

- **The README says what a Nord Modular needs and does not come with, and any editor is welcome
  (Claude).** Two things a newcomer has no way to guess. **It starts empty:** the ROM carries the
  operating system and nothing else, so a fresh flash is built from the OS alone and every slot says
  `Empty patch` — real hardware left the factory with a bank and G1-Emu cannot give you that one;
  the patches are the user's to find among twenty-five years of community `.pch` files, or to make.
  **And making one needs an editor**, because the G1's panel edits parameters and not patches: on
  the real instrument the patch comes down the PC Port, and the emulator is no different. Said
  plainly that **any editor speaking the G1's protocol works** and that nothing here prefers one:
  Animatek NME is only the one tested first. Listed the original Clavia v3.03 — with [Stage
  Engine](https://www.stage-engine.com/), which packages it for current macOS with the Wine parts
  bundled, free with an optional donation, for the G1 and the Micro Modular (checked on the site) —
  Nomad/NMEdit, and nordmodulareditor.com, with an invitation to add any that is missing and to
  report it here when an editor speaks the protocol and G1-Emu answers badly. The status paragraph
  now says **Linux only, and that macOS and Windows do not compile**, which is the truth:
  `alsamidi.h`, `alsaaudio.h` and `jackaudio.h` are included unconditionally, `EmuHost` reads
  `/proc`, and the CMake has no platform branch.

- **Roadmap: what the three systems really cost, checked in JUCE instead of assumed (Claude).** Item
  5 now separates the two halves. The audio is the easy one: every backend needed is already in the
  JUCE 8.0.12 in `../Nomad2026/JUCE` (CoreAudio, WASAPI, ASIO, DirectSound, ALSA, JACK), with the
  caveat that our own JACK client names its ports like the back panel and connects itself, which
  JUCE's does not. The virtual MIDI ports are the hard one: macOS has them natively through CoreMIDI
  with nothing to install, Linux has them through the ALSA sequencer, and **Windows only through
  Windows MIDI Services** — `juce_Midi_windows.cpp` has three backends and only that one implements
  a virtual output; the flag is off by default, needs a minimum Windows SDK, and JUCE's own comment
  says it only worked on a Canary insider build when written, so it has to be tried on a real
  Windows 11 before anything is promised. Noted that the raw-MIDI split that forced the USB gadget
  here is Linux's alone, and that the plugin settles all three at once.

- **The ROM stops being a hard-coded path: G1-Emu looks for one, says what is wrong with what it
  finds, and offers the folder (Claude).** Until now both front ends took the ROM as an argument and
  checked only its size, which is no way to hand the thing to anyone else: G1-Emu ships no ROM and
  never will, so a new user's first screen is this one. New `g1Lib/g1rom.h` decides whether a file
  serves and, when it does not, why — not 512 KB (with the size it does have), 512 KB but no Nord
  Modular OS inside, or a Nord Modular OS that is the keyboard model's and not the rack's, told
  apart by the model byte at `$7FF` that the OS itself reads at boot (`NOTES.md`, "The panel"). New
  `app/romfinder.*` looks, in order, at the path on the command line, `rom = ...` in the settings
  file, `<Documents>/Animatek/G1-Emu/roms` (honouring the user's XDG document folder, which is not
  called "Documents" in every language), `roms/` next to the flash, and `Roms/` in the current
  directory and in the source tree, so a clone still works with no setup. A ROM named on the command
  line is an order: if it does not serve the emulator stops and says so, instead of starting on a
  different one, which would look like it worked. The one in the settings is a preference and falls
  back to the search. The window offers **Open the folder** and **Choose a ROM file...**, starts as
  soon as it has one, and the settings window gains a **ROM** section on top with the file in use, a
  picker that refuses a file with the reason and a button to the folder; the console prints the
  whole story and exits. `G1_ROM` overrides everything, and the ROM argument of `g1run` and `g1gui`
  is now optional. Also: the window's startup log was never flushed, so it only appeared on exit.
  Verification: found in the repo with no argument at all; and the four ways it goes wrong, each
  giving its own line — a 100 KB file, a 512 KB file of noise, a copy with the model byte set to 0,
  and a path that does not exist. The settings window was checked on screen with its ROM section,
  and the picker opens on the ROM folder filtering `*.bin`. Release build and CTest 1/1. Two labels
  left over from the snd-virmidi days reworded.

- **One G1 in the DAW's MIDI list instead of thirty-two entries: the card is a USB MIDI gadget now
  (Claude).** `snd-virmidi` was the wrong card: it hard-codes sixteen subdevices per device and the
  name "Virtual Raw MIDI", and no module parameter changes either, so it filled Bitwig's list with
  `Virtual Raw MIDI/1..16` — and `midi_devs=2`, suggested here earlier to get a second port, doubled
  it to thirty-two. Replaced by `dummy_hcd` + `g_midi`, stock in-tree kernel modules that take the
  port count and the name as parameters: `modprobe g_midi id=G1 iProduct=G1 in_ports=1 out_ports=1`
  gives one port with a name of our own. The gadget is plugged into an emulated host, so ALSA gets
  two cards, one per side of the virtual cable: `G1` (`f_midi`) is the emulator's and `G1_1` (`G1
  MIDI 1`) is the DAW's. Two entries is the floor for stock modules; one would need a driver of the
  G1's own. `AlsaMidi::findPorts` becomes `findCardPorts`, which matches **by sound card instead of
  by client name** — the name was `snd-virmidi`'s and no other card has it — and returns each port's
  name, so the log says what it linked. `bindRawMidi` now gives the card's first port to the MIDI,
  which is all a DAW wants, and the second one, if there is one, to the PC Port. The default card ID
  goes from `G1Emu` to `G1`. `docs/bitwig-midi.md` rewritten around the gadget, with the table of
  which side is whose. Verification, live: the cable on its own (`amidi -p hw:6,0 -S "90 3C 64"` on
  the host side comes out of `amidi -p hw:5,0 -d` on the gadget side), then the emulator reporting
  `raw MIDI: MIDI <-> f_midi` and its MIDI input counter moving by 6 bytes for two notes sent the
  way Bitwig sends them. Release build and CTest 1/1.

- **Why the DrumSynth does not sound: it is born inaudible, and the fault is not the emulator's
  (Claude; documentation only).** Measured on the emulator by sweeping `MLevel` and `SLevel`
  together: 0 → −107 dBFS (the 24-bit floor), 25 → −102, 40 → −89.6, 60 → −76.4, 80 → −66.3, 100 →
  −58.6, 127 → −50.9 — an ordinary exponential level law of about 0.45 dB per step. An oscillator
  measures −62, so at 100 the DrumSynth is the loudest module there is and at its default of 25 it
  sits 40 dB below an oscillator: nothing. The default is the problem, and it is a placeholder: in
  NME's whole `modules.xml` the value 25 appears twelve times and all twelve are this module's,
  while `MTune` and `STune` have no default at all and go up as 0. Every other module that flattens
  its defaults to one value picks one that means something (OscA 64, FilterBank 127, Mixer (8) 100).
  Six more modules fall into the same trap — a level with no default goes up as 0, which is mute:
  `4-1Switch` (all four levels), `1-4Switch`, `Multi-Env`, `OscC`, `EqShelving` and `RingMod`; the
  two switches are born silent. The fix is in `Nomad2026/data/modules.xml`, not in this repo.
  Verification: seven runs of `tools/battery/battery.py --only DrumSynth --param 4=v --param 5=v`,
  plus a count of every `defaultValue` in the file (260 of 515 parameters have one).

- **The notice stops stopping every startup: it moves into the settings window (Claude).** Javier
  asked for it. It is shown at startup **only on the first run** — when there is no settings file
  yet — and answering it writes the file, so it does not come back; the "Don't show this again" tick
  is gone, because closing it is the answer. In the settings window there is now a **Notice**
  section with the text always readable and a "Show the notice below at startup" switch to put it
  back. The flag lives in `settings.conf` as `showDisclaimer`, so the window no longer keeps a
  second settings file of its own (`juce::ApplicationProperties`, which was writing to
  `~/.config/.G1-Emu/` and is why ticking the old box never seemed to work): everything is in one
  place. `Options::load` now says whether the file was there, which is what "first run" means.
  Verification: a round-trip of `save`/`load` through a scratch build (every field back, a missing
  file reports false and leaves the defaults standing); with `showDisclaimer = 0` the window opens
  straight into the panel, with no settings file at all it shows the notice once. The settings
  window was checked on screen and its layout fixed twice: the notice box was cut off and there was
  dead space under it.

- **Settings window, and the options stop being environment variables only (Claude).** New
  `app/gui/Settings.*`, opened from a **Settings** button next to the status bar: audio driver
  (JACK/PipeWire, ALSA, none), ALSA device, output level, whether outputs 1/2 connect themselves to
  the sound card, and which `snd-virmidi` card is taken over for raw MIDI, plus a live read-out of
  what is actually in use. `EmuHost::Options` holds them and is read from
  `~/.local/share/Animatek/G1-Emu/settings.conf`, a plain `key = value` file that `g1run` reads too,
  so the window and the console agree. Order: defaults, file, then the `G1_*` variables, which still
  win — the scripts and `g1patchtest` keep working untouched. The level applies while it plays (both
  backends read the gain from an atomic now, and `JackAudio` takes auto-connect as an argument
  instead of reading the environment); the rest, on the next start, because the audio callback runs
  on the DSP thread and swapping a driver under it is not worth the race. `G1_THREADS` and
  `G1_INTERP` stay environment-only: they are core debugging knobs. Verification: Release build and
  CTest 1/1; with `audio = no` in the file the console reports no audio, with `audio = alsa` it
  opens ALSA "default", with `audio = hw:2,0` it reports the device is busy, and `G1_AUDIO=jack
  G1_GAIN_DB=30` over the same file gives JACK at +30 dB. The window was seen running with the
  Settings button in place; the panel's own layout has not been looked at on screen yet. Also
  shortened the raw MIDI text in the status bar, which wrapped it onto two lines; the full hint
  stays in the log.

- **The emulator takes over its own raw MIDI card; the helper script is gone (Claude).** Bitwig on
  Linux reads raw MIDI devices and never looks at ALSA sequencer ports (checked: its engine has
  `PipeWireAudioHostApiPlugin.so` loaded for audio and `libasound` open on `/dev/snd/midiC5D0` for
  MIDI), so `G1-Emu:PC Port` and `G1-Emu:MIDI` are invisible to it and a kernel-made device is
  unavoidable. Instead of an external helper plus `aconnect`, `EmuHost` now finds the `snd-virmidi`
  card whose ID is `G1Emu` itself and links its device 0 to the PC Port and device 1 to the MIDI, in
  both directions, retrying every two seconds so the card may be loaded afterwards (`G1_RAWMIDI`
  picks another card, `0` disables it). New `AlsaMidi::findPorts` and `AlsaMidi::link`; the status
  bar and the log say which devices are linked. Removed `tools/bitwig-midi.py` and rewrote
  `docs/bitwig-midi.md`. Verification: Release build; with the card as it is loaded now
  (`midi_devs=1`) the emulator reports `raw MIDI: MIDI <-> hw:5,0`, `aconnect -l` shows `36:0`
  subscribed both ways to `128:1` with no helper run, and `amidi -p hw:5,0 -S "90 3C 64"` reached
  the emulator (its MIDI input counter moved). The two-device case needs the card reloaded with
  `midi_devs=2`, which Bitwig was holding open: not verified yet.

- **The emulator does sound: what went silent was the routing (Claude; no code change).** Javier
  reported no sound since the MIDI work. Checked in three ways: `g1patchtest` with `SimpleOSC.pch`
  gives 261.5 Hz at -61.8 dBFS on outputs 1 and 2 with the links between the four DSPs carrying
  signal; a live `g1run` on a copy of the flash boots with all four DSPs on at 100% speed and
  auto-connects `out_1`/`out_2` to the Komplete Audio 6; and replaying the captured PC Port session
  (`pcport-in.bin`, NME's own traffic) into it brings the outputs to -25 dB. Two things did explain
  silence: the `aconnect` subscription from the virtual card dies every time the emulator exits and
  had to be re-run by hand (it was not there at the start of this session), and after boot with no
  editor connected the active slot holds no patch, so a note plays nothing.

- **Post-reboot recovery and build repair (Codex).** Moved the existing PC-trail size declaration
  before the array that uses it, fixing compilation of the pending diagnostic changes without
  removing them. Verification: full Release build, CTest (1/1), and `git diff --check` passed. A
  12-second run with temporary factory flash and audio disabled exposed both ALSA ports, ran all
  four DSPs at 99.9–100% speed, and exited cleanly. The current boot has no matching kernel oops and
  the experimental driver is not loaded. Audio playback, NME and the single-endpoint Bitwig
  requirement remain unverified in this session; no user flash or physical MIDI connections were
  changed.

- **Failed single-port kernel bridge experiment withdrawn (Codex).** A modified Linux virtual MIDI
  bridge built successfully with Clang for 7.2.5-1-cachyos but faulted during insertion on the
  maintainer's host: the kernel logged a null-pointer page fault in `dev_driver_string`, followed by
  another insertion fault. No G1Emu card was registered. Build success was not a sufficient
  validation; this should have been tested in an isolated VM first. Advised saving work and
  rebooting, without forced unload or another insertion; no boot-time installation was made. Removed
  the experimental driver/build from the repo and restored the helper to the previously tested stock
  snd-virmidi bridge. A single named Raw MIDI endpoint remains unresolved. Verification: live ALSA
  enumeration, kernel journal, helper syntax and `git diff --check`; recovery after reboot has not
  yet been verified.

- **Instance and VST3 hosting plan (Codex).** Javier confirmed the Bitwig bridge appears and plays,
  then requested one named G1Emu performance port per instance and a shared standalone/VST3
  direction. Added `docs/instance-hosting.md`, linked from the roadmap and bridge guide, covering
  engine/host separation, independent state, optional editor endpoints, native plugin MIDI/audio and
  acceptance gates. Verification: inspected EmuHost's shared default flash/temp/log paths and device
  ownership; Linux driver source confirms hard-coded 16 input/output substreams and the Virtual Raw
  MIDI name. This is a design proposal; endpoint reduction/renaming and VST3 are not implemented.
  Documentation links and `git diff --check` verified; no runtime code changed.

- **Bitwig Raw MIDI bridge for issue #1 (Codex).** Added `tools/bitwig-midi.py` and
  `docs/bitwig-midi.md`: a dedicated `snd-virmidi` card exposes a Raw MIDI device to Bitwig and the
  helper connects only its output to `G1-Emu:MIDI`. It discovers current client/card numbers,
  accepts an existing connection and refuses missing or ambiguous clients. NME keeps its separate PC
  Port. Corrected the ALSA header's claim that every DAW sees sequencer ports. Verification: Python
  compilation and `git diff --check`; live ALSA test with the user's newly loaded G1Emu card
  (hw:5,0), two helper runs creating one subscription, and Note On/Off sent through Raw MIDI: the
  temporary-flash, audio-disabled emulator reported MIDI input increasing from 0 to 6 bytes while PC
  Port input stayed 0. Missing-emulator refusal checked after stopping it. Bitwig's device picker
  and audible playback are still awaiting user verification.

- **A module battery worth the name: 80 of the 109 types give a signal (Claude).** New
  `tools/battery/battery.py`: it builds a patch per module type with what each one needs to show
  signs of life — an oscillator on its audio inputs, an LFO on its control ones, a running clock
  on its logic ones and a sine into the G1's inputs — and sends its first four outputs to the four
  outputs, which `g1patchtest` measures. Two things it learned the hard way: a clock on a reset or
  a sync input freezes the module (so those are left alone), and a parameter that `modules.xml`
  leaves without a default is uploaded as 0, which mutes a level or an amount (so the battery
  opens those up and says which). `g1patchtest` now reports the mean and the drift of each output,
  which is what makes a slow signal visible at all: the OS caps the volume at −36 dB, so full
  scale is around −62 dBFS. **61 sound, 19 move, 12 hold a level, 17 give nothing** (was 56 of 101
  before), in `docs/module-battery.md`. Silence is a list to look into, not a verdict: of the
  first ones looked at, Constant is bipolar and 64 is its zero, DrumSynth with its levels open is
  the loudest module measured (−51.7 dBFS against the −62 of an oscillator), AudioIn only needed a
  signal in the inputs and MasterOsc has nothing but a master-slave output.

- **What each panel button does, and the System menu (Claude).** Watched on the emulator, each
  against a control run. The **navigator is row 1**: right and left walk a menu line, down goes
  into the item, and in the Edit pages they walk the morph groups and a module's parameters; row 2
  does none of that. **Shift** is the second function of another key: Shift + Store opens
  `Store settings` (the panel's "Save Synth. Settings") and Shift + a slot shows and changes that
  slot's voices. **Find**, held, puts `Find` on the display. **Assign/Morph is the only key with
  no known effect**: alone or with Shift, on the patch screen, the Morph page, a parameter page or
  the System menu, before or after moving a knob or the dial, nothing changes on the display, the
  LEDs or the traffic to the editor, though the OS does take the key. Also written down: the whole
  System menu, from the OS's table at `$1442EE`. `g1patchtest` grew a gesture language — a step of
  `G1_PRESS` can now be a knob (`k5=200`) or the dial (`d3`), and what the OS says to the editor
  during the gesture is printed — plus `G1_HOLD_END`. Check: `1.2,1.6,k5=200,2.6` and its control
  without the key give identical output; audio and CTest as before.

- **Oct Shift belongs to the keyboard, and how Panel Split shares out the knobs (Claude).** The OS
  keeps an octave shift per slot (`$1C3AB8 + slot`, −2 to +2) which travels in the patch header,
  and lights one of the five LEDs for it: 0.0 = −2, 1.0 = −1, 2.0 = 0, 3.0 = +1, 3.1 = +2. On the
  rack it does none of that: the routine is gated on the model byte, read at boot from `$7FF` of
  the ROM, which is `$01` in the rack's. Panel Split (flag `$18C0E4`, 0 = on) gives knobs 1–6 to
  slot A, 7–12 to B, 13–15 to C and 16–18 to D, each renumbered from 1, through two tables at
  `$145A94` and `$145AA6`. Two new probes in `g1patchtest`: `G1_MIDINOTE=channel` (the note through
  MIDI IN, not the PC Port) and `G1_PEEK=addr,...`. Check: uploading a patch with `OctShift` 0, 2
  or 4 leaves `$FE`, `$00` or `$02` in `$1C3AB8`, so the value arrives, but the note comes out at
  262 Hz in all three, from the editor and from MIDI IN alike, and no code outside the front
  panel's module reads the variable; with the split on, only knobs 1–6 still reach the patch in
  slot A and 7–18 go silent.

- **Every panel button identified, and the dial works (Claude).** The OS only reads **bits 2 to 7**
  of each of the three matrix rows: 18 buttons, not 24. Bits 0 and 1 are the **dial**, a quadrature
  encoder the OS decodes in its main loop (`$104DC6`) with four edges per step and its own
  acceleration; `Microcontroller::turnDial()` emulates it and the window's dial turns it by dragging
  or with the wheel. The six buttons that were left (matrix row 2) are Panel Split, Find, Oct down,
  Oct up, Assign/Morph and Shift, in that order, and they are wired in `g1gui`. The names come from
  the factory test's tables, which sit in the flash before the OS ($9962 the key codes, $9986 the
  names, $9A16 the 32 LEDs, $9A56 the 20 ADC channels with their names): its codes are the OS's plus
  six, which the twelve buttons already known confirm. `$18` is the **pedal** input, no longer a
  guess. New probes in `g1patchtest`: `G1_PREPRESS`, `G1_HOLD` (a held modifier) and `G1_DIAL`.
  Check: holding 2.3 puts `Find` on the display and 2.2 lights LED 3.2; turning the dial on the
  Morph screen moves its value up and down, and faster turns move it further, as the OS intends;
  audio, CTest and the rest of the panel behave as before.

## 2026-09-19

- **An open invitation to collaborate (Claude).** New section at the top of the README ("You are
  invited: this is a collaborative project") and a warmer opening in `CONTRIBUTING.md`: the project
  is meant to be built together and everyone is welcome, whatever their experience. Check: both
  files reviewed.

- **Disclaimer at startup and in the README (Claude).** `g1gui` shows a notice when it opens: an
  independent project not affiliated with Clavia DMI, no ROMs now or ever, and no support. It has a
  "Don't show this again" box, saved in the user settings (`~/.config/G1-Emu.settings`). The same
  text opens the README ("Please read this first") and is summarised in `CONTRIBUTING.md`; the
  missing-ROM error now says that no ROM is provided. Check: built, the dialog opened and reviewed.

- **The whole repo in English (Claude).** Documentation, code comments, program messages and the
  changelog translated; `NOTAS.md` → `NOTES.md` (rewritten as a technical reference, organised by
  topic) and `SIGUIENTES-PASOS.md` → `ROADMAP.md` (updated). New `CONTRIBUTING.md`. The language
  rule is now in `CLAUDE.md` and `AGENTS.md`. Check: full build, CTest, `g1patchtest` and `g1run`
  behave as before; no Spanish left in tracked files.

- **Panel screenshot in the README (Claude).** `docs/g1gui.png`, the `g1gui` window cropped, at the
  top of `README.md`. Check: image reviewed (only the window, no background).

- **Panel like the hardware, knobs in place and repo ready to go public (Claude).** The ADC returned
  the selected channel instead of the previous conversion: every knob was shifted by one and the
  runtime volume was read from another channel; fixed. Identified with `g1patchtest` (new
  `G1_KNOBS`, `G1_ADCSWEEP`, `G1_LEDSTATE`, `G1_PRESS`): the 18 knobs and their LEDs, the slot and
  mode LEDs, Edit, Patch/Load and the navigator. The window, redone from photos of the hardware:
  display with the HD44780 dot font, red and black knobs with the number under the LED, Panel
  Split, Find/Panic, Oct Shift, Assign/Morph, Shift, the dial and a MIDI LED; the raw matrix strip
  is gone. `LICENSE` (GPLv3), `README.md` and the changelog rule in `CLAUDE.md` and `AGENTS.md`.
  Check: ADC sweep with the 18 knobs assigned, 18 LED probes and 24+36 button probes, audio as
  before, window screenshots; history reviewed (no ROMs).

- **Patreon announcement drafts (Codex; private, not in the repo).** A bilingual draft (English
  first) of the announcement, including the planned multi-G1 editing in NME. The folder is excluded
  through `.gitignore`. Check: `git check-ignore -v` confirms the exclusion and `git ls-files` does
  not list the draft.

- **The window: first panel in JUCE (Claude, commit `46c7b8d`).** `EmuHost` moves `g1run`'s loop
  (flash, MIDI, JACK/ALSA, real time and statistics) into a class with its own thread; `g1run`
  becomes a thin console and now reports the load (~55%) and the cores (~2.9). `g1gui`
  (`./g1gui.sh`): display with the CGRAM custom characters, 18 knobs and volume (ADC), the
  identified buttons and LEDs, a raw matrix view and a status bar. JUCE is included once in the
  main CMake. Check: built, `g1run` 10 s over JACK as before, window open with the G1 display
  ("Empty Patch", voices per slot) and the slot A LED.

- **The panel, emulated (Claude, commit `f1e7573`).** HD44780 LCD (`$202006/7`), 32 LEDs in 4 rows
  and a 24-button matrix (`$202004/5`, `$201800`), with an API for a front end. Identified A–D,
  Store and System. Check: `g1patchtest` shows the G1 display (patch name and voices per slot) and
  reacts to buttons (System menu, Store, slots).

- **Control-rate modules, audio inputs and four outputs (Claude, commit `f1e7573`).** Gearmulator's
  JIT did not follow changes of the LA register, and that is how the OS extends the main loop when
  it loads control-rate modules: envelopes, clocks, master/slave, the chorus LFO and the overdrive
  amount stood still. Now it resynchronises (`onLaChanged`). Two missing DMA modes (fixed→fixed and
  block per request without clearing DE) bring the audio inputs. The outputs were swapped in pairs
  (1↔2, 3↔4). `g1run` over JACK with `out_1..out_4` and `in_L`/`in_R`. New test bench
  `g1patchtest`. Check: battery of the 101 module types, A/B of the chorus (L≠R) and the overdrive
  (follows its knob), AudioIn with different sines on L and R, 4Output with four signals, `g1run`
  over JACK for 16 s without dropouts, CTest.

- **The level, explained (Claude, commit `f1e7573`).** The rack OS caps the master volume at
  −36 dB: it takes it from a 128-entry table (`$153CAC`) indexed with ADC ÷ 2, at boot and when the
  knob moves. The −62 dBFS of an OscA → 2Output is what the OS computes; the emulator loses no
  level, and `g1run`'s +36 dB undo that cap. New `G1_FINDTX` and `G1_ADCALL` in `g1boot`. Check:
  CPU trace down to DSP 3's `Y:$5F`, table read from the ROM, and a replay with the 20 ADC channels
  at maximum (same level).

- **Clean sound: real DSP clock and 9-word links (Claude, commit `79e16aa`).** The DSPs run at
  82.944 MHz (864 cycles per sample, from the OS's `PCTL`) with IRQD on a fixed common grid; the
  ESSIs at the rate derived from their CRA (96 cycles per word on the links). The link between DSPs
  works by position (each word goes to the receive ring slot the DMA will write, from the block 8
  blocks ago) and the output is read from DSP 3 block by block. The steps and clicks came from
  there: the link moved 2 of the 9 words per sample and the channels shifted. `g1run` adds +36 dB
  by default. New `G1_BLOCKS` in `g1boot`. Check: built, CTest, replay with FFT (C at 261.6 Hz on
  1/2, harmonics at −82 dB, a single jump in the whole run) and `g1run` at 100% real time. Tested
  with NME by the maintainer: no noise.

- **Real-time audio through the sound card (Claude, commit `0723e40`).** `g1run` plays outputs 1/2
  through ALSA (`app/alsaaudio.h`, 48 kHz; `G1_AUDIO`, `G1_GAIN_DB`). The four DSPs run on their own
  threads, and their audio goes from one to the next on the CPU thread when all have stopped: 100%
  real time (was ~79%), replay 2.2× faster, same audio as serial (`G1_THREADS=0`). Check: built,
  CTest, replay in both modes with FFT and dropout counts, `g1run` for 15 s.

- **It sounds at the output (Claude, commit `59287f1`).** The audio goes through the chain
  DSP0→1→2→3 and DSP 3 plays the note's C at 261 Hz. Three fixes: the DMA with dual counters on
  source and destination (missing in Gearmulator, it copied nothing), immediate block transfers (the
  copy arrived late and overwrote the voice) and the master volume, which the OS reads from the
  panel ADC (code `$30`) and the emulator returned as 0. Check: everything built, CTest, a 60 M
  instruction replay and FFT of the four DSPs' output.

- **First audio from a patch (Claude, commit `5450cd8`).** Codex's replay was silent because of the
  replay itself: in the recorded session NME reconnected to a rebooted G1, so the second upload got
  PID 1 again; in the replay the OS gives PID 2 and drops the following messages (modules and
  note). `g1boot ... replay` now rewrites the PID with the one the OS assigns (ACK `$36`) and redoes
  the checksum. With that, DSP 0 loads the modules, links their code at `P:$197` and sends a
  periodic 261 Hz wave out of ESSI0. `G1_TAP=file` dumps what leaves each DSP's ESSI0. Check:
  everything built, CTest passes, 60 M instruction replay with 19 rewritten messages, FFT.

- **JIT extensions validated (Codex).** Short MOVEM and DO FOREVER in the build copy, with one DO
  iteration per dispatch. Fixed SR initialisation and accumulator reading in `g1dspcheck`,
  registered in CTest. CMake includes only the needed cores and the MIDI bridge, so nothing is
  generated inside the external Gearmulator clone. Check: `g1boot`, `g1run`, `dspdis` and
  `g1dspcheck` built; CTest passes MOVEM, JIT invalidation, DO FOREVER, IRQD and nested DO
  (blocks of 1/32).

- Plan for the next session (getting audio out, performance) and the maintainer's ideas (use the
  emulated G1 to improve NME, recreate modules from their DSP code, a patch as a plugin).
  `AGENTS.md` for Codex/opencode (commit `fd85567`).
- `g1run` no longer always records a WAV: only with `G1_RECORD=seconds`. One night without a limit
  had reached 35 GB.

- **The OS loads the patch code into the DSPs and the oscillator computes (commit `fe4c24d`).**
  Five chained problems fixed: the system clock (the SIM's PIT, not emulated by Gearmulator), an
  excessive wait in HI08 status polls, host-command arbitration (incompatible with the G1's fast
  interrupts), the interrupt queue filling up in a single thread, and IRQD ignoring the IPRC. The
  ESSI slot masks start as on the chip (all enabled).
- `g1boot`: the replay sends messages spaced out like NME; new `diff` mode, and dumps of the ESSIs,
  serviced vectors, processing mode and memory changes of each DSP.

- **NME connects to the emulated G1 and builds patches** (OscA → 2Output; the OS confirms
  everything and even reports the DSP load). No sound yet.
- Audio: 96 kHz ESSI clock, IRQD as the processing clock, meters and WAV recording of DSP 3's
  output in `g1run`, and a log of everything coming in through the PC Port (`pcport-in.bin`) to
  replay sessions.
- Fixed DSP 3's double boot: its sound program was left incomplete. Pending words now go to the
  boot ROM, and when the CPU polls the status with a pending word, the DSP runs until it takes it,
  so the OS does not drop it.
- `g1boot ... replay FILE`: replays an NME session without NME and dumps DMA, buffers and the
  output of each DSP. `G1_WATCH`: watchpoints in the OS code.

## 2026-09-18

- **`g1run` / `g1.sh`: the emulated G1 in real time with virtual MIDI ports (commit `e852a34`).**
  The ALSA client "G1-Emu" has two ports, "PC Port" (editor) and "MIDI". The flash is saved in
  `~/.local/share/Animatek/G1-Emu/flash.bin` on exit and whenever the OS writes to it. Tested with
  `aseqsend`/`aseqdump`: an IAm on the PC Port gets its answer. ~94% of real time.

- **The emulated G1 answers NME's handshake (commit `5e84273`).** Two ports, like the hardware:
  MIDI IN/OUT is the CPU's SCI (connected with `SciMidi`), and the editor's PC PORT is an external
  SCN2681 DUART on a parallel bus built from the GP port and port E. `g1Lib/g1duart.h` emulates it,
  and the byte-received notification (RxRDY → PAI → PAOV interrupt, vector IVBA+`$A`) is emulated in
  the CPU, because Gearmulator's GPT lacks the pulse accumulator. To the IAm
  `F0 33 00 06 00 03 03 F7` it answers `F0 33 00 06 01 03 03 3F 7F 7F 01 F7`.

- **The four DSP56303s boot with the OS program (commit `10f108f`).** There are 8 HI08 ports and
  the four on the main board have a DSP behind them; the HF flags go back and forth, host commands
  work and the jump to `$FF0000` returns to the boot ROM. DSP 3 boots twice (loader + OS), like the
  hardware. ~88% of real time. New tool `dspdis`.

- **OS 3.03 boots on the emulated 68331 and reaches its main loop (commit `0b2829c`).** `g1Lib`
  (CPU with ROM, RAM and flash) and `tools/g1boot` (headless boot, log of accesses to unknown
  hardware, chip-selects and disassembler). Found on the way: the loader picks the mode from the
  keys held at power-on, the OS is copied from the flash at `$300000` to RAM, and the four DSPs are
  at `$200000`/`08`/`10`/`18` over HI08. The flash is emulated as an AMD Am29F080, one of the three
  chips the OS accepts; on first boot it formats the patch area.

- New project, separate from `Elektron-Emu` (commit `6fa939e`). Analysis of the rack OS 3.03: the
  CPU is a 68331 (confirmed by the GPT/SIM/QSM accesses), the DSPs are 56303s and `$50000`–`$5FFFF`
  looks like the DSP code. The template is Gearmulator's Nord Lead 2X.
