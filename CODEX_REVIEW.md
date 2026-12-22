# Codex review — G1-Emu

**2026-12-13 · Reviewed `45edb23` (`main`), against the previous review at `5bc2afa`.** This
replaces the December 7 report, not the release notes. I reviewed the new knob type-table lookup,
CI and release changes, the Windows first-run guide and host test plan, and revisited the current
DSP scheduler, plug-in runner, PC Port and persistence paths for performance and release risks.
Third-party code was checked at integration points; this is not a full core audit.

**Follow-up, 2026-12-22 (Claude).**

- *Done:* the three findings on the Windows test plan; the plug-in's failed saves, which now keep the
  Stores and retry ("Expose actual durability", its data-loss part); the standalone waiting in its
  audio loop for a bank file another G1 holds (the worst of performance item 2; the write itself is
  still made from that loop). The slice/early-call estimator had already been fixed in the working
  tree (`Runner::beginBlock`), as was the queue batching of item 3.
- *Open, none a known failure:* a single owner for PC Port uploads with tests for overlaps and
  disconnects; showing in the window whether a Store is on disk; `bench.sh` attributing an
  Expanded's time per worker; panel snapshots instead of reading the live RAM; the first-run guide's
  opening; and `g1vst3check` on the direct link instead of the virtual port.

## Release assessment

**Correct the Windows test plan before using it as a release gate.** It currently asks testers to
use a MIDI route the shipped plug-ins do not open, leaves the Micro's shared bank file exposed,
and does not exercise the loader it names for #95. None of those findings says that alpha.32
fails to run on Windows. The installer, real drivers and DAW behavior were not tested in this review.

The six issues from the first report are not refiled: generation-tagged DSP job handoff, Knob
Follows Patch, Store on close and swap, replay from stored bank positions, oversized FX input,
and large-block clock output were addressed in `7feb68f`. The Dec. 11 change in
[`KnobMap::typeTable`](g1Lib/g1knobs.h#L145-L157) resolves the type table from the running ROM/OS
instruction and falls back to the original address; it does not make the other OS RAM offsets
portable. The `macos-15` pin changes the runner selection, not the supported OS floor or the
universal build. It is not evidence that the plug-in has been exercised in a DAW.

## Findings in the new changes

| Priority | Finding | What to change |
| --- | --- | --- |
| P2 | [Windows editor test](docs/windows-test-session.md#L49-L50): the test puts loopMIDI/Clavia in every DAW session and lets a successful developer endpoint test substitute for it. The stock plug-in's [`openPcPort`](app/plugin/Processor.cpp#L393-L412) requests only an owned JUCE port on Windows, not manual pairs; the preview backend is a separate standalone build ([`CLAUDE.md`](CLAUDE.md#L73-L78)). A Windows update cannot switch the binaries to that backend. | Test NME direct link per plug-in instance. Test Clavia via loopMIDI in the stock **standalone** and via owned endpoints only in the opt-in **standalone** build. Record the two results separately. |
| P2 | [Windows session setup](docs/windows-test-session.md#L37-L39): the procedure later Stores patches but only backs up `flash.bin`. The Micro shares `flash-micro.bin` across front ends, so a Store in the test can overwrite a real Micro bank without a backup ([`CLAUDE.md`](CLAUDE.md#L125-L133)). | Use an isolated profile for the test host and standalone, with separate rack and Micro test flash. If using the normal profile, back up both banks and settings before starting, and use explicitly designated test positions. |
| P2 | [Windows upload test](docs/windows-test-session.md#L51-L52): NME uploads cover the external PC Port path, not #95, where **Presets → Load .pch** blocked its own second packet in the plug-in. A green run could miss a repeat of that regression ([alpha.32 release notes](docs/release-notes.md#L14-L22)). | Test both paths independently with at least one multi-packet file. For #95, require successful completion from the Presets page, then verify the slot plays. |

## Windows: recommended test order

[`WINDOWS.md`](WINDOWS.md) is the user setup; [`docs/windows-build.md`](docs/windows-build.md) is the
local developer procedure; [`docs/windows-test-session.md`](docs/windows-test-session.md) is the DAW
checklist. Update the first-run guide's opening to put the choice up front: **NME direct link**
(standalone or plug-in, skip loopMIDI), **Clavia/legacy editor** (standalone with two loopMIDI
directions), or **performance MIDI** (the DAW track for a plug-in; the keyboard chooser or separate
MIDI pair for the standalone). Say what the installer supports today, rather than tying it to a
Microsoft rollout date. Then run the developer checks separately:

1. **Start with the exact installed release**, a clean rack 3.03 ROM and a known clean Micro OS
   for Micro (the rack ROM alone cannot run it). Record the emulator and NME versions, DAW and
   plug-in format, ROM/OS variant, Windows build, CPU, audio driver, sample rate and buffer. The
   alpha.32 release recommends NME 0.29+; 0.21 in `WINDOWS.md` is the minimum for direct-link
   discovery, not the recommended version for checking upload fixes. Use the repo's
   [`Test Audio.pch`](test-patches/Test%20Audio.pch) and [`Test MIDI.pch`](test-patches/Test%20MIDI.pch).
   Repeat rack recall on the official 3.03b update ([stability gate S1](docs/stability.md#gate-reproduce-on-the-clean-rom));
   keep G1-Mods as a separate compatibility run.
2. **Native Windows:** run the REAPER VST3 smoke test via [`bench.ps1`](tools/reaper/bench.ps1) with
   scratch data, then test Cubase's ASIO-Guard and background-driver switches independently.
   Change the ASIO buffer while playing; check both audio and the editor after returning to
   the DAW. Compare Live, including G1-Emu FX with a routed input. A module edit releasing a
   held note is expected; require a fresh note to play before counting persistent silence.
3. **Run persistence and timing checks separately.** Close immediately after an acknowledged
   Store; reopen a clean instance and read the bank. Have two instances Store into distinct test
   positions and re-read both. Save/reopen the project and check slots, voices, synth settings
   and knobs separately from the banks. Soak at one, then two or more instances; record the
   first dropout and the end-of-run counter, not just load. A VM is useful for builds or a
   deterministic failure, not for latency and ASIO conclusions.
4. **Gate the experimental MIDI Services test separately.** Do not infer activation from the
   Windows update date. Use `g1midicheck` on the opt-in x64 build and require WinMM visibility,
   independent note and SysEx routing, and clean teardown/reopen. The developer guide records a
   stuck service on the affected component: stop and reboot if teardown fails. A pass does not
   change the release's default; promoting the backend also needs a redistributable runtime and
   a supported fallback policy. Keep NME's direct link and the standalone's two distinct
   loopMIDI directions documented while that is unresolved.

## Performance: measure in this order

Separate **emulated DSP overruns** (missed sample clocks inside emulation), **audio underruns**
(the host ran out of ready frames), and **callback deadline misses** (host wall time). A clean
headless render only measures the first and the throughput of that render. A status bar load
percentage is not any of these counters and does not measure total per-instance CPU.

**Current headless baseline.** On Linux x86-64 (Ryzen 7 5700X, Release, LTO off),
[`bench.sh`](tools/bench/bench.sh) ran the ten patches for three emulated seconds each, with the
default four workers. Regular reached **4.19–4.92×** real-time throughput and Expanded reached
**2.44–2.63×**, with zero DSP overruns throughout. These figures are for a single headless engine,
not a multi-instance CPU budget or a speedup over the December 7 run.

An Expanded worker sweep used WavetableSynth, SimpleOSC and 4VoiceChoir, twice per setting, in
`1 → 2 → 4 → 4 → 2 → 1` worker order. The six-run ranges per setting were **0.88–0.99×** (one),
**1.31–1.51×** (two) and **2.43–2.64×** (four), all without DSP overruns. One worker was slower
than real time here; four remains the sensible default. Measure real DAW headroom and total CPU
before drawing conclusions about multi-instance scheduling.

| Order | Experiment | Acceptance test |
| --- | --- | --- |
| 1 | **Fix the attribution before tuning threads.** [`bench.sh`](tools/bench/bench.sh#L28-L44) ranks DSP-labelled buckets as threads. Expanded actually assigns two DSPs per worker, and CPU fallback time still goes into the DSP bucket in [`waitDsp`](g1Lib/g1mc.cpp#L364-L374). Measure per real worker and account separately for CPU emulation, stolen work and waits. Keep four DSP workers as the default until there is DAW evidence. Compare 1/2/4 workers in the same build with cold and warm runs separated; capture process CPU and callback p99 with 1/2/4 instances at 64/256/1024 frames. | Three repeats per setting, same patch and host/driver settings, rate, power plan and ASIO-Guard setting. Report xruns, missed deadlines and DSP overruns separately. Do not compare Linux with Windows to infer a code speedup. |
| 2 | **Take standalone bank I/O out of audio pacing.** [`EmuHost::run`](app/emuhost.cpp#L781-L793) synchronously saves every five seconds when dirty. [`SharedBanks::replay`](app/sharedbanks.cpp#L237-L286) uses another emulator to read the snapshot and holds the destination file lock while booting and writing a second emulator. A Store can stall the standalone behind that lock even on a fast CPU. Snapshot at a safe boundary, save/coalesce on a worker, and retain the dirty revision on I/O failure. Preserve the final flush and confirmed-Store replay semantics in [`CLAUDE.md`](CLAUDE.md#L125-L133). | Stress simultaneous Store, hot close and project reopen; deliberately contend on the scratch-profile file lock. Check no audio underrun, no lost acknowledged Store and no write over a fresher bank. Measure replay/teardown duration separately. |
| 3 | **Reduce host-side overhead without changing emulated time.** Profile spin/wake costs after the generation-tagged handoff. Measure batching the SPSC input/output cursors in [`AudioBridge`](app/audiobridge.h#L175-L203) and separating producer/consumer cursors by cache line. For the panel and host parameter names, publish coherent LCD/knob snapshots rather than repeatedly traversing the live 68k RAM; resolve the type table at a safe boundary after boot or OS change, not by caching a live pointer indefinitely. | Only take a change if callback or CPU cost drops. Keep audio and MIDI placement identical with changing block sizes and test in-place FX buffers, engine swaps and modified OSes. |
| 4 | **Leave ESSI timing last.** The [roadmap](ROADMAP.md#L184-L192) already describes a one-sample phase change from coarser ESSI ticks and no system load gain from optimising only DSPs 1–3. Profile DSP 0 and host-port waits on the heavy patch first; keep codec word and inter-DSP link timing explicit. | Regular and Expanded golden WAVs, Micro smoke/soak, AudioIn, clock/control-rate and multi-packet upload checks. If timing is intended to change, explain the difference instead of re-recording the goldens. Core fixes stay in the build overlays ([`AGENTS.md`](AGENTS.md#L12-L13)). |

## Remaining code and test debt (not regressions in this diff)

- **Treat upload ownership as one state machine.** The runner's [external editor and internal
  clients](app/plugin/runner.cpp#L294-L332) still coordinate using SysEx and upload flags. Add a
  local multi-packet fixture and exercise each client attempting to start while another owns the
  port, including fragmented SysEx and disconnect before completion. Do not infer that either #81
  or #95 has returned from source inspection alone.
- **Expose actual durability.** The [plug-in sync worker](app/plugin/Processor.cpp#L1100-L1127)
  clears the pending flag and consumes recorded Store positions before attempting file I/O. If
  that attempt fails, the error is only logged and another save is not scheduled without a new
  write. Add a fail-then-retry test against a scratch profile; distinguish confirmed by the OS
  from persisted and make partial replay safe to retry.
- **Make the headless gate honest.** Replace the legacy virtual-port part of plain `g1vst3check`
  with an explicit direct-link test and keep the virtual-port acceptance test separate. Exercise
  the clock merge and oversized FX blocks through the processor, not only the clock generator.
  In a large, fast real-time callback, [clock slicing](app/plugin/Processor.cpp#L837-L870) calls
  `Runner::process` more than once. Its [early-call estimator](app/plugin/runner.cpp#L120-L140)
  should measure actual host callbacks, not these internal slices, so an underrun on the later
  slice cannot create its own wait budget. Add a paced, queue-starved test before changing it.
  The ROM-free CI gate cannot certify full boots, editor connectivity or real DAW/audio behavior.

## Verification

- Fresh out-of-tree Linux x86-64 Release build (`G1_LTO=OFF`, native backend): built `g1run`,
  the main VST3, `g1vst3check`, `g1patchtest` and the G1 test executables. The DSP overlay
  matched all 25 replacements; the 68k overlay configured and compiled.
- `ctest -L g1`: **20 passed, 1 skipped, 1 blocked**. `g1presetstest` skipped its flash-backed
  cases because the scratch profile had no populated banks. `g1directlinktest` failed to start
  either endpoint; an independent loopback bind returned `EPERM` in this sandbox. The runner
  tests passed on Regular, Expanded and Micro, and both shared-bank tests passed.
- `g1runnertest --presets-upload` loaded all four BellsMorph packets with the keeper and settings
  link active. `g1vst3check --buffer-change` passed the reentrant activation check at 256, 1024
  and 128 frames; this is not a real ASIO audio test. The loopback was unavailable to `--slots`
  and `--store-close`, so neither counts as a plug-in persistence pass in this review.
- The knob bench reported `OscA / Freq coars`, 64 of 127, on factory 3.03 and official 3.03b.
  A separate probe of `KnobMap::read` with synthetic RAM selected a relocated table at either
  instruction site and fell back for an unrecognised opcode and an out-of-RAM immediate. This
  did not test a G1-Mods image or GUI in this session.
- All **20 golden WAVs** (10 Regular, 10 Expanded) matched the existing references byte for
  byte in both threaded and serial mode. Reference files, ROMs and the maintainer's writable
  flash were not changed.
- No Windows, macOS, ARM, installed DAW, physical audio interface or external synth was tested.
