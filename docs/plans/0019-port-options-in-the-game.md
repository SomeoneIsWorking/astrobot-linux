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

2026-12-30: built, not yet seen in the running game, so behind `--options-menu` (`play` and `serve`): the title screen loads the
menu's level too, and a fault in it could keep the game from starting. How the menu works: decomp `docs/notes/options-menu.md`.

- `astrobot_probe/port_settings.py` owns the settings: pages, titles, values, defaults, what a value does at start, and the
  player's file `~/.config/astrobot-linux/settings.json`. `play` starts with it, with or without the menu; a command-line switch
  wins for its run. Fullscreen and frame generation take the launcher's choice the first time.
- `astrobot_probe/options_menu.py` writes a run's copy of the menu's level and text files with the port's pages in front, made
  from the game's Accessibility page. The install is only read.
- `native/src/options_menu.*` ties the rows to the values when a page opens; `port_options.*` holds them while the game runs,
  lets them act and saves them on each change.

| Page | Rows |
|---|---|
| Graphics | Small Shadows, Model Detail (both at once); Shadow Quality, Grass Shadows (next start) |
| Display | Fullscreen, Render Resolution, FSR Upscaling, Frame Generation (next start) |
| the game's | Camera Controls (the Controls page), Accessibility, HDR Settings (only with HDR on) |

Proven by `options_menu_test` (the game's own row code steps the port's rows: shown, drawn, saved, reopened) and
`tests.test_options_menu` (links, rows, tab icons, texts in every language, values into the next start).

Left:
- One run that shows the menu; then the pages come without the switch.
- Audio: the menu has no sound entry to extend, and the port has no volume of its own. To read first: what
  the game passes to `sceAudioOut2PortSetAttributes`, where a master volume could sit.
- Display has no icon of its own; both port pages carry the screen icon.
- The port's texts are English in every language.
- No entry was found that does nothing on a PC: the HDR page already stays away without HDR.
- Flowers, small-object size and grass density, once their pieces are native.

## Design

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
