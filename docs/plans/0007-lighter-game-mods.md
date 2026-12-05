---
id: 0007
title: Mods that make the game lighter at some cost in fidelity
status: in progress
created: 2026-12-05
---

The user (2026-12-05, Fedora):

> Also like I said, you can mod the game to make it less demanding, maybe there is a case where
> even if this was a fully native PC game, the graphical fidelity is too much for my CPU/GPU/RAM,
> in that case, it might be considered to mod the game to be less CPU/GPU/RAM intensive by
> sacrificing fidelity or something else idk

Earlier, on the same question for the Ally: "Up to you, you can mod the game to be less demanding
too" (plan 0006, Decisions).

Each mod is a game setting the decomp names (astrobot-decomp), applied as an option of the launch
(`serve`, and `play` once it is worth shipping), measured in Aerial Garden against the unmodded
game on both machines, and judged by its frames.

## Candidates, from where the frame goes (Aerial Garden)

- Render size per DRS level: done, `--render-scale` (plan 0006). +18-22 % on the Ally at 15 W, nothing on
  this PC (bound by the command processor there).
- Foliage: the instanced vegetation draws (`vs:a93d2973527d02e9`, a wind vertex shader of ~2,600
  guest instructions) are the costliest pipeline on both machines (1.6-3.6 ms per draw on the
  Ally). Fewer instances or a shorter draw distance for vegetation cuts GPU and command-processor
  work together.
- Shadows: 1,700-2,060 draws per frame into 2048x2048 depth (6.4 M triangles); a smaller map,
  fewer cascades or a shorter shadow distance.
- Level of detail: a bias toward lower LODs cuts the G-buffer pass's 7.6 M triangles.
- Draw count is the PC's bound (command processor at one core): any mod that removes draws helps
  there too.

## Settings found in the executable (2026-12-05, decomp `opt/mods`)

- LOD: the render settings object (`g_gfx_settings`) carries the engine's own `EnableLodRatioBias`,
  `LodRatioBias`, `EnableLodLevelBias`, `LodLevelBias`, zeroed by its constructor and set again only
  by a debug command. `serve --lod-ratio-bias X` / `--lod-level-bias N` set the constructor's
  constants (decomp `docs/notes/lod.md`). Not yet measured; the ratio's unit is unknown, so the first
  runs try -0.02, -0.05 and -0.1 in Aerial Garden and look at what pops.
- Shadows: the sun shadow map is declared 2048x2048x3 with two constants, and the stage's viewport
  follows the texture. `serve --shadow-map-size 1024|1536` lowers it (decomp `docs/notes/shadows.md`).
  Shadow draws stay the same in number (this cuts raster work, not command-processor work). Open: how
  the lighting shaders sample it; the frames decide.
- Per-area scene parameters (`SceneParameter`, from level data) hold `DirShadowFar`,
  `DirShadowCascadeCap` (1..3), `DirShadowMapSize` and `ShadowRatioCullingPixelCount`; their readers
  are not found yet, so they are not levers yet.
- Foliage: no density or distance setting found. The grass strings (`TallGrassInterval`,
  `GrassFrequency`) belong to reflected component properties from level data.
- The render-scale mod rewrites only the size arrays; three switch-based size lookups and the tiled
  lighting grid arrays keep the full sizes (decomp `docs/notes/drs.md`).
