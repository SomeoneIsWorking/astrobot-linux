---
title: The landing banner shows black boxes while it animates
status: open
---

The banner during the flight in ("LET'S GO!", "RESCUE TIME!") has one or more solid black boxes for part of its animation. The user, 2026-12-06, on
the Fedora PC, was not sure what it was and thought the original may do the same. It is not worked on until the user says that it differs from the PS5.

Seen:

- 2026-12-06, both with and without the repair of the grass flash (issue 0013): its right part is a black box.
- 2026-12-31, hidden run with new renderer and library, Sky Garden by the usual way, 45 s after the level was called and 7 s after FSR was switched on: two joined black boxes at the upper left, the
  lettering cut into shifted rectangles, white dots, a red ring in two halves, a violet bar. 1.4 s earlier there is no banner. The pictures of 12-06 are gone, so the two cannot be laid side by side.

What it is: `data/prein/ui/odx/nx_ui_level_start_rescue`, with animations of its own for in, idle and out. Its six materials (`JsA_PT_Effect...SG`) read the textures
`nx_ui_text_transition_distortion_m`, `_dummy_add_d`, `_dummy_shapes_0_d` and `_dummy_shapes_1_d`. Shifted rectangles, dots and rings fit those names, so the cut-up look is most likely the
banner's own. Two of its materials are called `name_2_mat_jp` and `name_4_mat_jp`: the Japanese lettering belongs to the model and is no wrong language, the map and
menus of the same run were in English.

Older than native drawing: the boxes were there on 2026-12-06, before any native piece, so neither the choice of parts nor the new renderer brought them. That FSR has a part is unlikely for the same reason.

Not known: which of the materials draws the boxes, and whether they are black on the console. To find out: capture a frame with a box and look at that draw's inputs.
