---
id: 0008
title: Shader compilation is a big issue
status: open
created: 2026-12-05
---

Reported (2026-12-05, Fedora, while playing through Painted Wall):

> Also shader compilation is a big issue, I've seen github repositories showing that people ported
> PS5 shaders to PC so might worth a look

To look at: the renderer's pipeline cache (`_PipelineCache/PPSA21567.bin`), its precompile and
journal knobs (`KYTY_SHADER_PRECOMPILE*`, `KYTY_PIPELINE_JOURNAL*`, `KYTY_PIPELINE_PREFETCH*`), and
public work translating this title's PS5 shaders ahead of time (prior art: read only, licences
checked before anything is taken).

Follow-up (2026-12-05, Fedora):

> Hmm no AnyPS5 already seems to cover the shaders so maybe we don't need an external source for
> shader work

So the work stays on AnyPS5/Kyty's own pipeline cache and precompile path; no outside shader ports.

Follow-up (2026-12-05, Fedora):

> heavy shader compilation lag everytime during that transition so cached shaders don't seem to help

> The transition was from outer galaxy to inner galaxy

That is the outer galaxy map to a galaxy's inner view (logged as level `underwater_aerial_garden`
for the first galaxy); the stall repeats every time although `_PipelineCache` persists between runs.
