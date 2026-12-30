# Ledger — plan 4, correctness

- 2026-12-19 `15a11e8` WaitThreadEnd read its timeout from the wrong register. The user confirms: no more crash after movies.
- 2026-12-19 `182f25c` launcher menu on R3/Guide; Esc sent along with a pad press is ignored.
- 2026-12-19 `0452c13` `vhtfm` lost its translation. The spawn was inside a warehouse.
- 2026-12-19 guest clock: about 90 ms per vblank, now 16.7 ms.
- 2026-12-19 `060caa0` `vcst` always loaded constant 0, so every rotation was the identity.
- 2026-12-22 GE fog. Spec `2026-12-22-ge-fog-design.md`. Implemented by Claude; Qwen (omp) was given the unit test and
  produced nothing in over four minutes, so it was stopped.
- 2026-12-22 `305e1d6` is the fog commit. CI passed on the three systems.
- 2026-12-22 task 2, first part. References on YouTube: `T_TXBKyM95Y` (stage 1) and `B8UMHFgsCtU` (from power-on, first play).
  Ruling: the sword on Rikimaru's back and the item in the dial come from replayed saves. From power-on he has neither, as here.
- 2026-12-22 button prompts. The replaced icons lost their transparency (black box), and only 8 of the 32 face and shoulder
  textures were known, so most prompts kept the PSP symbol. All hashes were computed from the icon table in guest RAM
  (0x340 apart, own palette and shared highlight palette) and checked against the ones seen in play.
- 2026-12-22 task 2, garden: right-hand bush, then left and forward hayate between the bushes, then the stealth kill of the
  second guard from behind, unseen. Done twice from slightly different angles.
- 2026-12-22 README, supporters, contributors, RecompLauncher manifest and packages. All user files now follow
  `RECOMPLAUNCHER_DATA`. The Windows program no longer needs the Visual C++ redistributable. From the unpacked zip, in a
  path with spaces and accents, the manifest's setup and play commands work; RecompLauncher itself was not used.
- 2026-12-22 the pause menu did not stop the game: guest threads kept running behind it. `psp_threadman_pause` now holds them
  and the guest clock. Checked in the middle of a movie.
- 2026-12-22 `RS_LIVE` step mode: the game stays frozen between commands, so mission 1 can be played move by move.
- 2026-12-22 being detected works as designed: alert, escape in smoke, torn clothes and restart of the area; the second time
  death, "mission failed" and retry. Hiding in time and the guard searching the bush work too. The straight edges in the smoke
  are its flat sprites cutting the ground, not a renderer fault.
- 2026-12-22 the launcher speaks the game's five languages. One setting for both; the first start follows the system's language.
- 2026-12-22 areas 2, 3 and 4 played through, matching the video: sword, shuriken, bamboo tube, water, boxes, swimming, kills
  from above, from water and chained, "Save and Quit" and resuming in the middle of the mission.
- 2026-12-22 the coloured flash of suspicion: its straight edges are in the game's own data (six 64x64 sprites, texture
  `17B73129`, whose borders are cut and not black, blended by absolute difference). Not a renderer fault.
- 2026-12-22 `RS_LIVE` steps now count the game's vblanks. They counted the monitor's frames, so the same commands gave another
  result whenever the PC was faster. A recorded route now plays back identically.
- 2026-12-22 dark red ribbons drift away from Rikimaru in the last area. The game draws them itself: three strips of 32 vertices,
  effect sheet, colour RGB 20,6,8 at 39% opacity, and grey ones in the mind's eye. Not a renderer fault. Probably wind carrying the
  smell of blood after the sword kills; not proven, and the reference video does not show them.
- 2026-12-22 mission 1 finished. Areas 5 and 6 played through and compared with the video: rafters, strangling from above, hiding
  a guard in a hedge, the storehouse, both cutscenes, the merchant killed from the beams, the TENCHU screen, the summary (rank C)
  and the ending movie. The game saves by itself; a fresh start reloads that save and mission 2 begins and gives control.
  Limits of this check: played on Windows with the GPU renderer, frozen between commands (`RS_LIVE`), in several sessions resumed
  from mid-mission saves. Not yet played in one sitting at normal speed, nor on a Steam Deck.
- 2026-12-22 the user, on the Deck: always starts in front of an enemy. Every Linux package so far held C generated on 19 December
  at 17:28, before the `vhtfm` and `vcst` fixes: `build-linux.sh` generated it only when missing. 239 of 614 files were old. The
  earlier check of the Linux package only reached mission 2's pause menu, so it could not show this. Both packaging scripts now
  always regenerate; Linux and Windows C are identical. A new game from the AppImage starts on the road, as on Windows.
- 2026-12-22 the user, on the Deck, second try: mission 1 starts well, but A also opens the game's menu, some buttons cannot be
  told, no sword, sound a little crackly.
  - A: Steam's desktop layout types Enter with A, and Enter is START. The same key made the prompts switch to keyboard letters.
    `input.c` now tells echoes from real keys by timing (test: `tests/test_input.c`). Not yet confirmed on the Deck.
  - Texts: the guide's sentences are UTF-16 in `volume.dat`, loaded once and never moved; their × ○ □ △ now follow the controller.
  - Sound: the game queues at most two buffers, and time lost was never made up. 55 s of play in WSL with a dummy device: a
    playing channel ran dry 150 times (252 on two cores), now 1 to 3. The log says when it happens. Costs 60 ms of delay.
  - Sword: as in the original from power-on. Rikimaru finds it in the second area (ruling above).
- 2026-12-22 "L" and "R" in the guide's sentences follow the controller too (LB, L1, Q). Each language is one file with a table
  of offsets, so the sentences that name a button are rewritten in RAM the game never uses and the table points there. The game
  looks addresses up when a mission loads: a sentence must keep its place. This replaces the search for symbols in every file
  read, which could also have matched data that is not text.
- 2026-12-22 the user finished mission 1 on the Deck, saves included. Start still opened our menu at times: Steam types Esc with
  it, and later than 120 ms when Start is held. While a pad is in use Esc is now ignored during play (R3 and Guide open the
  menu). Reproduced with the previous package, gone with this one.
- 2026-12-22 the user decided that releases carry no code of the game: the launcher builds it on the player's PC
  ([design](../specs/2026-12-22-build-on-the-players-pc-design.md)). On the 12-thread PC: 22 s, and the same speed in game as the
  single program (13.9 s against 14.0 s of CPU for the same minute). Setup, quitting halfway and resuming were tried.
  - Ruling: the library needs unwind tables on Windows. A guest thread ends with `longjmp`, which walks the frames there, and
    `-ffreestanding` drops the tables: the game closed with 0xC00000FF at the title.
  - Not measured yet: the time on a real Deck.
  - The final packages were tried from a fresh folder on Windows (only System32 on the PATH) and on Ubuntu: setup from the ISO,
    then the start of mission 1.
  - Open: the toolkit test `hle` failed once in nine runs ("a sleep nothing wakes returns after its tick"). It gives the other
    thread 1 ms, which a busy PC can exceed. The threading code was not changed here.
- 2026-12-22 the crate that turns green in area 6 is the game's own ninja vision (Triangle held), not a rendering fault.
  Traced at the start of area 2: without Triangle no green or red draw; with it the game draws separate models with green
  vertex colours and a white 1x1 texture, and guards with the lights off and a pure red ambient. Lamps turn blue. The crate
  itself was not traced; it has the same colour and only turns green while Triangle is held.
- 2026-12-22 first Mac package, Apple silicon, added to the v0.1.0 release; its source is this commit, later than the tag.
  - The game's library did not link: macOS wants libSystem in every library. `gamecode/libSystem.tbd` is a stub, so no SDK is needed.
  - Tried on macOS 26.6 (M-series, 8 threads): setup from the ISO with only the package's compiler, 24 s; the start of mission 1
    with both renderers; FFmpeg loads and the movies open. Not tried: the rest of the mission, saves, controllers, sound by ear.
- 2026-12-30 RecompLauncher's four rows (Easy Setup, Straight to Game, Game Settings, Cloud Saves), for v0.1.1.
  - The settings on the game's page are `settings.cfg` itself; the setup writes that file for a new player, so the page shows
    what the game will use (language and the Deck's resolution are chosen by the program).
  - `keeps_copy`: after an update the setup works from `<data>/disc`, without the ISO. `copy.txt` names the ISO that is in
    there (size and time); with the same one and the code built, the answer is "Already built" at once.
  - The Mac package ships the file too and is built by `.github/workflows/package-macos.yml`, started by hand.
  - The Windows zip was driven with the file's own arguments, not inside RecompLauncher itself.
- 2026-12-30 Ko-fi in the launcher (user's request, layout approved on a mock-up): a card with a QR code in the main screen's
  panel, also while the game is built, and a "Support the project" row in the main and pause menus. The code is a fixed
  25x25 table for https://ko-fi.com/gomualbe, checked by reading it back from screenshots; another address needs a new table.
  The same card is in FabStyle. A UI script never opens the browser.
- 2026-12-30 v0.1.2 published: the Ko-fi card and READMEs in fr, de, es, it. A change to README.md's player part goes into the
  translations too; tests/test_readmes.py fails when links, commands or releases differ. Windows and Linux packages driven
  through setup and play, the browser seen opening the page on Windows; Mac built and started on GitHub only.
- 2026-12-30 v0.1.3: `.cso`, `.zso` and `.chd` besides `.iso`, all through `src/platform/disc.c`, told apart by content. libchdr
  v0.3.0 (BSD) is fetched like SDL; its miniz unpacks `.cso`. The ISO 9660 walk moved out of psprecomp's `container.c`, whose
  change would have made every player's game build again. Checked with the real disc: the ISO, a CSO, a ZSO and two CHDs (`createdvd`,
  `createcd`) give the same 1497 files. RecompLauncher refuses compressed files under `check.iso9660` and unless the label
  names their extensions: hence `ids` (which it does not read for the PSP) and the long label. PSN `.pbp` needs keys: no.
- Earlier plan: the user plays mission 1 on the Deck; then mission 2.
