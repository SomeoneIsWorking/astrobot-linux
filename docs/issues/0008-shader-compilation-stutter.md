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
