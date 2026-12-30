---
title: Three of the game's vertex shaders are compiled into invalid SPIR-V
status: open
---

`spirv-val` over the 325 game shaders in the replay cache of `aerial-4` (2026-12-31) rejects three vertex shaders: the recompiler writes two
blocks in the wrong order, so a value is used about 765 lines before the block that defines it. The control flow does compute it first, so the
value should be right and nothing wrong has been seen on RADV, but a driver may reject such a module.

Owner: the block order of the fork's SPIR-V emitter. Seen as `VUID-VkShaderModuleCreateInfo-pCode-08737` under the validation layer; that these
are the same three is not yet shown by a log.

Test to start from: `spirv-val` over every module that `shader_recompiler_compute_tests --journal-compile` makes.
