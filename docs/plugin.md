# The plugins from the inside

Moved out of `CLAUDE.md` on 2026-12-30. Read it before touching `app/plugin/`, `app/slotkeeper.*` or
`app/sharedbanks.*`.

## The VST3 (issue #7, beta)

`g1plugin` builds `G1-Emu.vst3` on `g1Core` alone: no ALSA/JACK backend, no file written except
`rom =` in the settings file when the user picks a ROM by hand, and `plugin.conf` beside it: how a
new instance's window starts (size and the extras' switches), as the last editor was left; a
project's own state still has the last word. Its one MIDI port is the PC Port:
`JuceMidi` (`app/jucemidi.h`) creates `G1-Emu PC Port` (`G1-Emu 2 PC Port`... per live instance) in
the processor, which keeps it across engine swaps, and the runner's worker polls it and sends the
G1's replies (`G1_PLUGIN_PC_PORT=0` leaves it out; on Windows JUCE makes no virtual port; in CLAP,
an instance created after the last one in its process closed has none, because JUCE 8 never
recreates its MIDI endpoints after shutting down). The 18 knobs are `KnobParameter`s, named after
what they move: the host's changes reach the ADC in `processBlock`, the panel's go to the host from
a timer, a new engine sets them (`knobsFromEngine`). 128 programs are Program Changes on channel 1,
since VST3 has no Program Change as MIDI. Outputs: Out 1/2 and Out 3/4 stereo, and the same four as
mono buses Out 1..4, off until the host turns them on (#27); a channel on both gets a copy.
`g1pluginfx` builds the same sources as **G1-Emu FX** (`G1_PLUGIN_FX=1`, VST3 category Fx, CLAP
audio-effect): its In L/R is on from the start, for hosts that never offer an instrument's input
(#76). FX also reports the runner buffering plus the minimal emulated audio-input pipeline;
the instrument's MIDI latency stays as before (`NOTES.md`, "FX input timing"). Both share the
instance numbers and the PC Port names.
**Threads:** a G1-Emu Micro runs its one DSP on the runner's thread (`g1runnertest --instances N` measures
many at once); every rack instance runs its DSPs on threads. Serial for the second and later ones was tried
and dropped (2026-10-26): it halves the CPU with the default patch, but real patches need more than
a core serially and a second instance alone dropped out in Bitwig. `Engine` still takes `_threaded`;
`G1_THREADS=0/1` overrides it. **With two or more Regulars in the process**, each worker keeps two of its
four DSP threads asleep while it holds its margin, and runs on all four for 2 s once half of it is gone
(`Microcontroller::setDspThreads`; `G1_DSP_THREADS` fixes the number). Two fixed threads are not enough: the
top speed drops 40 %, and two Expandeds dropped out, so an Expanded always keeps its four.
The host's transport reaches the G1 as MIDI clock (`app/plugin/hostclock.h`, #20): Start or Song
Position + Continue, $F8 at 24 per beat and Stop, merged in frame order with the track's MIDI,
whose own clock bytes are dropped while the host gives a transport. It moves the G1 only with its
MIDI clock set to external. `g1hostclocktest` tests the clock alone; `g1vst3check plugin.vst3
--clock dir` (dir: `g1patchtest ... tools/patches/ClockTest.pch --dump-packets dir`) measures
MIDIGlobal following the host at 120 and 90 BPM. The same target builds `G1-Emu.clap` when
`G1_CLAP_DIR` (default `~/src/clap-juce-extensions`, not Gearmulator's older copy) has
clap-juce-extensions; `clap-validator` passes it. The design is
`docs/instance-hosting.md`; what matters when touching it:

- **Pacing** (`app/plugin/runner.*`): a worker thread keeps the emulator `ahead` = max block + 5 ms
  (`G1_PLUGIN_MARGIN_MS`) past what the host has taken, and stops there. Events are queued at
  `consumed + latency + offset`, where `latency = ahead + guard` (0.5 ms, at least 32 frames): the
  guard covers the one-DSP-sync overshoot, so no event is ever behind the emulator and each reaches
  the G1 at the same emulated frame whatever the host's block sizes. `g1runnertest` checks that
  as bit-identical output between blocks of 256 and random blocks. The audio callback never runs
  the emulator nor locks; offline it waits for the worker. Underruns are paid back by dropping
  the late frames, so timing stays locked. **A host that processes ahead of real time** (ASIO-Guard
  in Cubase/Nuendo, REAPER's anticipative FX: bursts of blocks on a prefetch thread, #86) gets the
  one exception: a block called early, by the runner's own measure of the host's pace, waits for the
  worker for at most what it is early by (`G1_PLUGIN_WAIT=0` turns it off; `g1runnertest --burst K`
  simulates it). At a sound card's pace it never waits.
- **The engine's lock:** other threads read the G1 through `Runner::lockEngine()`, which the worker lets in before
  its next slice. A plain mutex gives no turns, and while a project goes back in the worker never rests: the
  host's main thread waited for good, and the DAW froze (`g1runnertest`, "state while racing").
- **State:** `Engine::userState()` (runs of bytes differing from the factory flash, with a hash of
  the factory flash, which only names the OS: a state saved under another OS still loads its banks
  and settings, with the OS in use, #25), gzip + base64 in XML, plus the 256 ADC values, the
  panel's two preferences, the last Bank Select/Program Change per channel (replayed at boot),
  **what each slot holds** (`<Slots>`, issue #25), and **the synth settings in use**
  (`<SynthSettings>`, issue #46, with the slots on and the active one, #75), stored with Shift+Store or not: the processor asks the
  `SynthSettingsLink` for them every 2 s, and on a restore writes them back once the `SlotKeeper`
  has put the slots back (a write during a slot's upload breaks it), checks they read back and
  retries up to 5 times, while the track's notes are held back (at most 15 s). The factory OS never
  loads stored ones and the update loads only Shift+Store's. The panel's knob turns come back as
  part of the slots (the keeper also hears the OS's Info message for a knob), and so do the System
  menu's patch settings (read again every 2 s while the System LED is lit). A state that cannot be applied is handed back
  untouched.
- **One memory, as on a synth** (`app/sharedbanks.*`, 2026-11-03): the banks are the rack's `flash.bin`
  or the Micro's `flash-micro.bin`, shared by the standalone and every instance. An instance starts
  from it (a project brings back its slots, knobs and settings, not its own banks; those are used
  only while there is no shared memory yet) and puts back what it stores 1.5 s after the flash was
  last written, under a file lock. Closing or replacing the plugin's engine flushes pending flash
  writes after stopping the runner. If another G1 wrote in the meantime, the plugin replays
  confirmed editor Stores from their bank positions in its flash snapshot. The standalone sets
  its banks aside when behind. `g1sharedbankstest` tests it; **`g1vst3check` writes into the real
  memory**: run it with `HOME` set to a scratch directory.
- **The Micro is its own plugin**, G1-Emu Micro (`G1_PLUGIN_MICRO=1`): G1-Emu is a Regular or an
  Expanded, never a Micro, and a project's state of the other kind is not loaded.
- **Slots** (`app/slotkeeper.*`): the flash does not hold a slot's patch (sent by an editor,
  loaded from the panel or a Program Change, edited since), so the `SlotKeeper` asks the OS for
  it over the PC Port like an editor (RequestPatch, 13 GetPatch) once a slot may have changed
  (the editor's edits, the G1's own Parameter and NewPatchInSlot reports) and the port has been
  quiet for 1 s, and hides its own traffic from the editor. It never speaks while an editor's
  upload is half sent. The runner gives the editor's bytes to the G1 only once
  `makeWay()` lets it: never during a restore's upload, nor before the reply to the one request the
  read has in flight (the OS drops a message right behind another); the read then starts again later. The
  settings' and the presets' links have a `makeWay()` too, which the standalone asks as well
  (`g1makewaytest`). On a restore it uploads the saved sections after the G1 boots, after the
  Program Changes. `getStateInformation` saves the slots as last read (an edit less than ~1.5 s
  old may be missing). `g1slotkeepertest` and `g1vst3check plugin.vst3 --slots` test it.
- **Engine swaps** (a project's state arriving) happen on the message thread with processing
  suspended; the editor drops its panel first (`Editor::engineGoing`).
- **Latency** goes to the host (`setLatencySamples`) only once `m_lifecycle` is released: Cubase
  and Nuendo answer a latency change, which a new buffer size is, by deactivating and reactivating
  the plugin from inside that call (#66). `g1vst3check plugin.vst3 --buffer-change` checks it.
- Known: a patch load runs slower than real time (host-port syncs), ~0.3 s of dropouts at the
  Program Change while the G1 is muted anyway.
- **The G1's MIDI OUT** (the SCI) is the plugin's MIDI output: the worker puts its bytes back
  into messages (`midioutparser.h`, no SysEx) at the host frame its sound plays at, and
  `processBlock` swaps the track's MIDI in the buffer for them (`Runner::takeMidiOut`).
