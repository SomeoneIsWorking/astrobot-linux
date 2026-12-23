---
id: 17
title: Whole groups of draws made the PC way instead of translated one by one
status: planned
created: 2026-12-23
---

# Whole groups of draws made the PC way instead of translated one by one

The user asked on 2026-12-23 (Fedora) whether rewriting the game for PC would help, and is open to the work and its tokens. The limit they set:
this PC and the Ally are weak for heavy testing, so the plan has to need little of it. Not started.

## Idea

The command processor's work per draw bounds the PC (issue 0005). A full rewrite of the game is out of reach and its own code already runs
natively. So one group of draws at a time (sun shadows first, then grass and flowers) is recognised and drawn together by the renderer, and
the rest stays translated.

## Testing it lightly

1. An upper bound first: leave one group's draws out in the replay of `aerial-4` (plan 0011) and read the instructions per frame and GPU time.
   No game run. A group that saves little when left out entirely is not built.
2. Build and compare on the replay, by counts and by the picture of the same frame.
3. The game itself runs once per finished piece, in one level, with every counter needed.

The replay feeds recorded graphics commands and does not run the game's code. Grouping done inside the renderer can be proven on it; a hook in
the game's code cannot, and needs game runs. The renderer is therefore the first place to try.
