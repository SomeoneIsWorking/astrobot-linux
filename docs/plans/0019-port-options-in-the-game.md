---
id: 19
title: The port's options inside the running game
status: open
created: 2026-12-29
---

# The port's options inside the running game

The user, 2026-12-29 (Fedora): the port may have its own options within the game, not only as launch options.

## Where it stands

Every option is a launch option today (`astrobot_probe/game_options.py`): most are patches made in the run's copy of the
executable before it starts, so none can change while playing. The native display list build now decides what is drawn, and
what it decides can follow a value that changes from one frame to the next.

## Design (not built)

- A menu drawn by the renderer over the game, opened by a controller combination and a key, used with the controller. The
  game gets no input while it is open. The game's own menus stay as they are.
- One owner holds the options' values and saves them outside the install; `play` starts with the saved ones and the menu
  changes the same ones.
- Changed at once: what the native build decides (small objects, small shadow casters, shared poses, later grass and
  flowers), frame generation if the renderer allows it.
- Changed at the next start, and marked so in the menu: what sizes the game's buffers (render scale, shadow map size, FSR to
  4K).

Order: small objects and small shadow casters first, as the native build already applies both limits; they prove the menu.
