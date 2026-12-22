# Ledger — plan 4, correctness

- 2026-12-19 `15a11e8` WaitThreadEnd read its timeout from the wrong register. The user confirms: no more crash after movies.
- 2026-12-19 `182f25c` launcher menu on R3/Guide; Esc sent along with a pad press is ignored.
- 2026-12-19 `0452c13` `vhtfm` lost its translation. The spawn was inside a warehouse.
- 2026-12-19 guest clock: about 90 ms per vblank, now 16.7 ms.
- 2026-12-19 `060caa0` `vcst` always loaded constant 0, so every rotation was the identity.
- 2026-12-22 GE fog. Spec `2026-12-22-ge-fog-design.md`. Implemented by Claude; Qwen (omp) was given the unit test and
  produced nothing in over four minutes, so it was stopped.
- Next: the user's test on the Steam Deck, then task 2.
