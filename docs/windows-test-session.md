# Windows test session: G1-Emu in real hosts

Planned with Javier on 2026-12-13. Most reports come from Windows (and Cubase/Nuendo), where the
plugin "does strange things" that never show on the Linux bench. This is the script for two or three
sessions on the Windows partition, one host at a time, to turn those reports into reproducible
bugs. It complements `docs/stability.md` (the release gates) and `tools/reaper/bench.ps1` (the
automated REAPER run); it does not replace them.

## Where to run it

- **Boot the Windows partition natively** for every DAW session. Dropouts, ASIO-Guard and driver
  behaviour only mean something on real hardware.
- **The VM (`windows-nvme`, libvirt) is for builds and quick repros only**: its audio is useless
  for timing. Never with the Windows partitions mounted in Linux.
- **Not Wine.** Cubase under Wine would test Wine, not what users run.

## Hosts

| Host | How | Why |
| --- | --- | --- |
| REAPER | Free evaluation, fully working | `bench.ps1` already drives it; anticipative FX like Cubase's ASIO-Guard, milder |
| Cubase Pro | Steinberg's trial: Steinberg account + Download Assistant; check the length on the trial page when starting it | The host with most complaints: blocklist, ASIO-Guard (#86), Release Driver in background, buffer change (#66), slot recall (#75) |
| Ableton Live 12 | Licence already active on the Windows partition | Second most used by testers (#19, #44, #53) |

Start the Cubase trial only on the day of its session: the clock runs from activation.

## Before the first session

1. Note the Windows build (`winver`) and whether Windows Update has the November 2026 non-security
   update (11D) or later.
2. **Windows MIDI Services fix (microsoft/MIDI#1047).** Fixed by Microsoft and shipped in the
   11D update for 25H2+, but enabled per PC up to 30-45 days later (so mid-December 2026 to
   mid-January 2027). Check it apart from the host sessions, with a **standalone** built with the
   Windows MIDI Services backend (`docs/windows-build.md`; alpha.32 does not carry it): do
   `G1-Emu PC Port` and `G1-Emu MIDI` appear in another program's MIDI list? The result says
   nothing about the released binaries, nor about the plug-ins, which never open a system MIDI
   port on Windows. If they do not appear, note the MIDI component version and retry later.
3. Install the latest release with the installer (not a hand copy), clean ROM (`rom =` the 3.03
   BIN, `os =` empty: a G1-Mods ROM invalidates the session, see `stability.md` S1).
4. **Protect the real memory.** The Stores below write into the banks every G1-Emu shares: the
   rack's `flash.bin` and the Micro's `flash-micro.bin`. With every G1-Emu closed, copy the whole
   `%APPDATA%\Animatek\G1-Emu` folder (both banks and `settings.conf`) somewhere else, and put it back
   after the session. Better still, use a Windows account made for the tests, which has its own.
5. Pick the bank positions the Stores will use and write them down, one per instance.
6. Empty `%APPDATA%\Animatek\G1-Emu\g1-emu.log`.

## The script (each host)

Mark each line pass / fail / not tried. On every failure: write the time, then copy
`g1-emu.log` right away (it keeps 256 KB and halves itself after that).

1. **Scan.** Does the host list G1-Emu, G1-Emu FX and G1-Emu Micro, or blocklist any? (Cubase:
   *Studio > VST Plug-in Manager*.)
2. **Sound.** `Test Audio.pch` sounds; `Test MIDI.pch` sounds on note, `MIDI in` counts.
3. **Editor.** NME connects over the direct link, to each plug-in instance. The original Clavia
   editor is a test of the **standalone** only (step 10): a plug-in has no MIDI port for it.
4. **Uploads**, two separate paths, each marked on its own:
   - *From NME* (the PC Port, #81): ten patches of different sizes, multi-packet ones included. Edit
     modules live: add, delete, cable (#63, #85 in G1-Emu FX).
   - *From the plug-in's own Presets page* (#95): **Load .pch** with a patch of several packets. It must
     say it finished, and the slot must play. An upload from NME does not exercise this one.
5. **Store.** Store into the positions chosen above, read the bank back (stability.md: the "Kick"
   store). Do it in G1-Emu Micro too: its memory is another file.
6. **Host stress.** Change the buffer size while playing (#66). Cubase: ASIO-Guard on and off,
   *Release Driver when Application is in Background* on and off, switch to NME and back.
7. **Projects.** Save, close the host, reopen: slots, knobs, synth settings, slots on/off (#25,
   #46, #75). Automate two knobs from the host (#93).
8. **Two instances**, each with NME on its own port; then three.
9. **Soak.** 30 minutes playing a clip, NME connected. Note load and dropouts at the end.
10. **Standalone.** Same 2-5 and 9 in `G1-Emu.exe`, plus the original Clavia editor through two
    loopMIDI cables (`WINDOWS.md`). If the backend of "Before the first session" step 2 worked, repeat
    the editor with its own ports and note that result apart. Watch for the app closing by itself (reported
    on Instagram, 2026-12-12) and whether the flash survives it.

## After each session

- One GitHub issue per new failure, with the log excerpt and the steps; a line in this file
  under "Results".
- Anything already fixed on Linux but failing here goes to `stability.md`, "To retest and close".

## Results

### 2026-12-30: REAPER 7.84, alpha.33 and a build of `main` with the two fixes below

Windows 11 build 26300, Ryzen 7 5700X, REAPER's own settings, every G1-Emu on a scratch `APPDATA`. Driven by
scripts, not by hand; the master was muted, so levels are what REAPER and the log measured. Animatek NME 0.30.0.

| Step | Result |
| --- | --- |
| 1 Scan | pass: G1-Emu, G1-Emu FX and G1-Emu Micro, VST3 (the first also as CLAP) |
| 2 Sound | pass: Test MIDI at -53.8 dBFS in the VST3 |
| 3 Editor | pass: NME on the direct link, on the instrument and on FX |
| 4 Uploads | from NME: rejected now and then with code 6 (#81), see below. Edits live in G1-Emu FX (57 adds, moves and deletes): no error, the sound kept on (#85). The Presets page: not tried |
| 5 Store | pass with `g1vst3check --store-close`; the Micro not tried |
| 6 Host stress | buffer change: pass with `g1vst3check --buffer-change` |
| 7 Projects | opening one could freeze REAPER, see below; slots and settings pass with `g1vst3check --slots` and `--settings` |
| 8 Two instances | pass, and three. A second Micro added while the first plays does not silence it (#102) |
| 9 Soak | not in a host: ten minutes of `g1runnertest --instances 3` with WavetableSynth: 0 dropouts, 4.3 cores |
| 10 Standalone | NME connects and uploads; the Clavia editor not tried |

- **REAPER froze on opening a project.** The main thread waited for good for the engine's lock, which the worker
  never left free while it raced. Seen in 5 of 27 runs with a build of `main` and in none of 19 with alpha.33, but
  the new check in `g1runnertest` ("state while racing") fails every time on alpha.33's runner too. Fixed: none in 24.
- **NME's uploads rejected with code 6 (#81).** NME gives a G1-Emu with the factory name one of its own, and sent
  it without waiting for an upload to end: between two packets, the OS drops the patch. The fix is in NME
  (`ConnectionManager::sendSynthSettings`).
- `g1vst3check` on G1-Emu Micro fails with this PC's Micro banks, on alpha.33 as well: positions 1 and 2 are empty.
- Not tried: Cubase (not installed), Ableton Live, Bitwig, the backend with Windows MIDI Services.
