# G1-Emu (for any agent: Claude Code, Codex, opencode)

The project instructions are in `CLAUDE.md`, the hardware and OS findings in `NOTES.md`, and the
plan in `ROADMAP.md`. Read them before touching anything.

**Picking the work up?** `docs/next-steps.md` is the short list, in order, with what is known
about each one and the traps around it.

Hard rules:
- **Everything in this repo is in English**: code, comments, messages, docs, changelog, commits.
- ROMs never go into Git nor into a release (`Roms/` is ignored).
- Do not modify `~/src/gearmulator-md-mm` nor `~/src/dsp56300-upstream` (third-party clones,
  GPLv3): they are linked from here. Core fixes go in `cmake/Dsp56300.cmake` / `cmake/Mc68k.cmake`.
- **Every change that goes into the repo gets its line in `CHANGELOG.md`, in the same commit.**
  No exceptions. Newest first, with who did it, what changes and the real verification; mark
  "local change, not committed" if there is no commit yet.
- In the maintainer's workspace, one line in the shared log when the work is finished (in Spanish):
  `cambios apuntar "G1-Emu" "<what changed, verification, commit>" -a <agent>`. Never edit that file by hand.
