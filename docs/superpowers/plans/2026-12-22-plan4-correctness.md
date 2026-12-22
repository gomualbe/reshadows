# Plan 4 — Correctness

> **For agentic workers:** use superpowers:systematic-debugging for each task, and superpowers:executing-plans or
> superpowers:subagent-driven-development to run the plan. Steps use checkboxes.

**Goal:** the game plays as the original, mission by mission.

**Method:** compare a run with footage of the original at the same spot, find the first difference, trace it to the
instruction, firmware call or GE command that causes it, write a test that fails, fix it, compare again.

**Spec:** `docs/superpowers/specs/2026-12-18-reshadows-design.md`

## Global constraints
- One root cause per commit, with a test where the runtime can be tested.
- `ctest` in `build/tkrt` passes, and both start paths (new game, loaded save) reach mission 1, before each commit.
- Qwen (omp) gets small, closed tasks on one or two files. Claude reviews every diff and discloses what was not checked.

### Task 1: mission 1 starts as the original
- [x] Movie player threads end before their memory is reused (`sceKernelWaitThreadEnd` arguments)
- [x] Spawn position (`vhtfm` keeps the translation)
- [x] Spawn direction and camera (`vcst` constant index)
- [x] Guest clock at the PSP's rate
- [x] Fog
- [ ] The user confirms on the Steam Deck

### Task 2: play mission 1 to the end
- [x] Guard at the gate: tips, approach and both stealth kills match the footage
- [x] Gate, garden, the guide's camera shots, wall hug, mind's eye
- [x] Button prompts: all face buttons and L/R in every variant, with the original transparency
- [x] Hiding: hayate between the bushes, second guard killed from behind
- [ ] Being detected by a guard
- [ ] The rest of the estate, up to the merchant
- [ ] Guide voices play in the order the stage's event file gives
- [ ] Results screen, save, start of mission 2

### Task 3: open differences
- [ ] Work through `docs/superpowers/notes/open-items.md`, most visible first
