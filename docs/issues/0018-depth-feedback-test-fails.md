---
title: The fork's DepthFeedbackKeep test fails
status: open
---

`shader_recompiler_compute_tests --draw-run-only` ends in `DepthFeedbackKeep failed at a content change orders later sampling: a
sampling draw after a content change kept the unchanged-contents proof`, and so runs nothing after it. It fails every time on a
plain build of the fork at c0d6945c (2026-12-30, Fedora), in the test program built on 2026-12-12, and with the draw packets of
plan 0003.

Not known: whether the test or the renderer is wrong. The renderer's side is `RenderExecutor::NoteDepthFeedback` and the kept
depth attachment in `AcquireRenderTargets` (`renderDraw.cpp`).
