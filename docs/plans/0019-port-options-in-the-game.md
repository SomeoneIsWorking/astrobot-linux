---
id: 19
title: The game's own options menu restructured as a PC game's
status: open
created: 2026-12-29
---

# The game's own options menu restructured as a PC game's

The user, 2026-12-29 (Fedora): the port may have its own options within the game, and they belong in the game's own options
menu, restructured the way a PC game's is. A separate overlay is not what is wanted.

## Where it stands

Every option is a launch option today (`astrobot_probe/game_options.py`): most are patches made in the run's copy of the
executable before it starts, so none can change while playing. The native display list build now decides what is drawn, and
what it decides can follow a value that changes from one frame to the next.

## Design (not built)

- The game's options menu, in its own look, sound and controls, with the pages a PC game has: Graphics, Display, Audio,
  Controls, and the game's own remaining settings (language, accessibility and the like) kept, none lost.
- Console-only entries that do nothing on a PC leave the menu.
- One owner holds the port's values and saves them outside the install; `play` starts with the saved ones and the menu
  changes the same ones.
- Changed at once: what the native build decides (small objects, small shadow casters, later grass and flowers).
- Changed at the next start, and marked so in the menu: what sizes the game's buffers (render scale, shadow map size, FSR to
  4K).

## Order

1. Decomp: how the options menu is built (code, script or data), what its entries are, how a value is read and saved.
2. One real port option in the game's menu, working and saved: small shadow casters, which the native build already limits.
3. The pages, then the remaining options.

The renderer fork's F10 cheat menu (`src/hybrid/cheats/`) stays what it is; the options do not go there.

First look (2026-12-29, static): the menu is made of 3D pieces under `prein/ui` (`nx_ui_option_header`, `nx_ui_option_item`,
`nx_ui_option_item_toggle`, `nx_ui_option_item_screen`), and the executable names a `PauseMenuRoom`. No file or string found that
lists the entries, so the layout is probably in the code, with names hashed; not confirmed.
