---
id: 0005
title: Very low fps while playing
status: open
created: 2026-12-05
---

Reported (2026-12-05, Fedora, the player's own launch `env-assets/play-logs/20261205-002510`):

> I'm somewhere at the game where it is VERY LOW fps

> resolve performance issues please

## First look (2026-12-05)

- `underwater_aerial_garden` (the first galaxy's inner view): 7-8 fps for minutes in play, about 40 fps in the pause menu
  over the same scene, with about the same draws per frame (~1,100). GPU busy 99%, game VRAM
  7.7 of 12 GiB, so GPU-bound, not VRAM-bound.
- AstroHybrid's `Docs/LINUX.md` notes the game's dynamic resolution floors at 2432 wide in
  gameplay; `KYTY_GPU_WIDTH/HEIGHT` only set the output. The Windows build has a fixed-1080p game
  patch that the Linux launcher does not apply.
