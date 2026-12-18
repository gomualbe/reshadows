# ReShadows

Native PC port of **Tenchu: Shadow Assassins** (PSP, ULES01237) by static recompilation —
Windows, Linux (Steam Deck) and macOS. Built on [psprecomp](https://github.com/sp00nznet/psprecomp) (MIT).

> Status: **early bring-up.** The recompiled game boots its main thread, allocates memory and
> starts its worker threads. Nothing is drawn yet.

No game data is included: you need your own copy of the European UMD (ULES01237) as an ISO.

Planned:
- Full-screen launcher that starts the game in the same window (no external renderer app)
- Any controller (SDL3), full remapping including Steam Deck back buttons, and in-game
  button prompts that match your pad (Xbox / PlayStation / Nintendo / Steam Deck)
- Higher internal resolution, widescreen, 60 fps where possible
- Distribution through recomplauncher

License: MIT. Tenchu is a trademark of its owners; this project is not affiliated with them.
