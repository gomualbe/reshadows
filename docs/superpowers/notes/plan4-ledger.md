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
- Next: task 2 from the garden: hide in the bush, second guard. The user's test on the Steam Deck is still open.
