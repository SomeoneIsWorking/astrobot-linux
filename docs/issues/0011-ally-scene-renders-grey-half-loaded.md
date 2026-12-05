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
