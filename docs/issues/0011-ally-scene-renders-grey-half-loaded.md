# 0011: On the Ally the level renders as a grey, half-loaded scene

## Report

> Ally run looks messed up a bit

(the user, 2026-12-05, watching the Ally during the `ally-built` measure run)

## Observed vs expected

- Observed: Aerial Garden at the end of `routes/level-quick.json` is mostly flat grey-blue; large
  wedges of the screen cover the ground and grass, a tree floats with a black trunk, grass blades
  streak across the lower left. Picture: the `ally-built` batch, `quick-end-1867.png`.
- Expected: the scene the PC shows at the same point (`scratch/measure/pass3-pc/`).
- Input: `tools/measure.py --on ally` (save `level-20261205`, 1920x1080, `underwater_aerial_garden`),
  any renderer.

## Known so far

- Pass 3 (2026-12-05) saw it in 7 of 15 Ally frames: every run from about 18:17 onward, in every arm
  including `base` (the installed renderer), with shorter runs and GPU busy at 99 %. Runs before
  18:17 were normal. So it follows the Ally's state at that time, not the renderer build.
- It shows with the renderer built on the Ally (`kyty_build.py --on ally`) too; that build's
  dependencies and exports match the PC build of the same revision.

## Cause

The Ally's kernel log shows two GPU hangs with graphics ring resets (`ring gfx_0.0.0 timeout`,
`Ring gfx_0.0.0 reset succeeded`) at 17:57 and 18:15; the grey runs start at 18:17. A ring reset
recovers the queue but not all GPU state, so every later run on that boot renders wrong. The hangs
themselves are issue 0009. The user, 2026-12-05: "I think Ally needs a restart". Rebooting over ssh
needs interactive authentication, so the restart is done at the Ally.

Rule from this: a measurement on a machine whose kernel log shows a GPU ring reset since boot is
invalid; check `journalctl -k -b | grep "ring .* reset"` before trusting a batch.

## Fixed

Restarted 2026-12-05 20:23 (over ssh through KDE's `org.kde.Shutdown.logoutAndReboot`, since the
desktop was unresponsive); the next run renders the normal scene (`ally-built-2`). `tools/measure.py`
now refuses an Ally batch after a GPU ring reset since boot and warns on the PC, whose resets have
not shown this damage.

## The PC too (2026-12-05)

> This PC also showing GPU issues same as Ally did
> I'll try to reboot the GPU

(the user, Fedora). The PC's kernel log shows GPU ring resets since boot (first at 16:21), so the
PC degrades after a reset as the Ally does; `measure.py` must refuse there too, and PC runs after
the first visibly wrong picture are invalid.

## Not every reset damages (2026-12-05 22:31:47, PC)

A ring reset during an FSR frame-generation session (issue 0009) left the PC intact: the desktop
stayed fine, and the grass-density run captured at 22:32:43 shows the normal scene at 33.2 fps, GPU
81% busy. The user: "It doesn't look affected by gpu reset" and "earlier when the game broke, the
whole desktop was also broken ... The desktop is fine currently." So the tools warn after a reset
instead of refusing, and a run after one is checked against a known-good run before it is trusted.

## PC resets from fault builds, 2026-12-06 15:22:49 and 15:23:29

Both were CP replays of deliberately corrupted stage 3 fault builds (issue 0009 has the arms), not
game measurements. No measurement batch overlapped: the last game batch on the PC (`resolve-s3`)
ended at 14:35, and replays hold the game lock. The PC was not rebooted. Bench replays after the
resets gave the same op digest (`3f6b09863474f605`) and resolution digest (`4486fe6a394e5209`) as
those before them. The stage 3 landing gates (15:25-15:33) and the CP profile (`replay-acct`,
15:33) ran after the resets; their counts are instructions, which a reset does not change, and
their digests match the runs before the resets.
