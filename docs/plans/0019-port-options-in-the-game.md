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

2026-12-31: worked in one run of the game (below), and part of every `play` since; `serve` has it with `--options-menu`. The title screen loads the menu's level
too, so a fault in it could keep the game from starting: `serve --check-start` first. How the menu works: decomp `docs/notes/options-menu.md`.

- `astrobot_probe/port_settings.py` owns the settings: pages, titles, values, defaults, what a value does at start, and the
  player's file `~/.config/astrobot-linux/settings.json`. `play` starts with it; a command-line switch wins for its run.
- `astrobot_probe/options_menu.py` writes a run's copy of the menu's level and text files with the port's pages, made from the
  game's Accessibility page, in front, and the port's rows on the game's Camera page. A page can have the Camera page's kind of list instead, one value
  between two arrows: Display does, since the five sizes have no room side by side. The install is only read.
- `native/src/options_menu.*` ties the rows to the values when a page opens; `port_options.*` holds them while the game runs,
  lets them act and saves them on each change.
- `native/src/output_volumes.*` and `sound_categories.*` own the volumes (below).

| Page | Rows |
|---|---|
| Graphics | Small Shadows, Model Detail, Shadow Quality, Grass Shadows (at once) |
| Display | Fullscreen, Render Resolution, FSR Upscaling, Frame Generation (at once) |
| Audio | Volume, Music, Effects (Off, 25 to 100 %, at once) |
| Controls | the game's two camera rows; Vibration (Off, 25 to 100 %), Motion Controls (at once) |
| the game's | Accessibility, HDR Settings (never on Linux: the runtime finds HDR displays on Windows only) |

### Sound

- Volume and Vibration scale the gain per channel the game hands to `sceAudioOut2PortSetAttributes` with every grain, in the
  native library, 0.005 a grain (a second from silent to full). Vibration is a port of its own (type 6), and the runtime turns
  it into rumble for controllers without a DualSense's sound card, so the row covers every controller.
- Music and Effects are parts of the gains of the game's own sound categories (decomp `docs/notes/sound.md`). The levels its
  scripts set for a television or headphones stay and are multiplied.
- The game has no category for speech, so speech has no volume of its own. Cutscene music is in the cutscenes' category and
  follows Effects.
- Not offered: the controller speaker's switch and volume (`ASTROHYBRID_DS_SPEAKER`), which do nothing on Linux.

### At once

What a row changes in the running game stays out of the run's executable (`game_options.from_args`).

- Grass Shadows: the lists of the two buckets of grass casters stay empty from the next frame on (`ListCuts::grass_shadows`).
  `list_choices_test`, `options_menu_test`.

- Shadow Quality: the renderer's frame takes the area's shadow map size from the frame's settings, and every reader follows that
  copy; the size is capped while it is taken (`native/src/sun_shadow_size.*`). The game keeps a texture of each size from its
  start, so nothing is made anew. `sun_shadow_size_test`: the game's own frame start and texture choice, the value changed
  between frames.

- What the renderer owns is told to it while the game runs (`native/src/renderer_options.*`, the fork's
  `hybrid/kytyGpuOptions.h`); the run's environment gives the value at start. The fork's `live_option_tests` and
  `options_menu_test` change each value while frames, or the pad's samples, go on.
- Motion Controls: the relay of the pad's sensors starts and stops. The game's pad library keeps an orientation, so on switching
  off the relay turns it back to rest first.
- Frame Generation: the present thread takes the change between two frames (the fork's `renderer/frameGenSwitch.h`). Before it, the
  generated frames still queued are shown. The device is made ready for it at every start, which costs nothing while it is off
  (149.6 M against 150.3 M instructions a frame in the replay). Switched every 8 frames in a replay under the validation layer:
  presents went on after each change, no error beyond those of generation left on (issue 0020). A start with it off has no display
  times in the `Present 10s` line after switching it on; the line says so.
- Fullscreen: the window has one state (the fork's `window/fullscreen.*`), which F11, Alt+Enter, the desktop and the row change.
  A change past the menu is saved and shows in the open menu (`OptionsMenu::update`, called through the menu's own frame).

- Render Resolution: 720p, 900p, 1080p, Auto (default), Dynamic. Auto draws at the window's size: each frame takes the render level whose width is nearest to the
  16:9 picture in the window's real pixels (the renderer's `KytyGpuWindowSize`), so it follows resizing, fullscreen and another display. The levels end at 1280x720
  and 3840x2160; a 2560x1440 window gets 2432x1368. With FSR on it is the window over 1.5 (plan 0023). Dynamic is the game's own choice by load, as before.
  `native/src/render_levels.*`
  gives the game two more levels, 900p and 720p, before it starts: longer size tables, and stages of their own from the
  game's own loop. A fixed size goes through the game's switch for a fixed level; its two controllers never reach the added
  ones. A file from before this keeps its meaning: "1" is Dynamic, 5/6 and 2/3 are 900p and 720p.
  `render_levels_test`: Dynamic gives the unpatched game's levels frame for frame, a fixed size holds under any load, Auto has the right level in the frame after the window changed, and
  every reader of the size tables is known. `render_stages_test`: the game's five levels are built as before; the added two
  have 1080p's 231 textures, the 104 that follow the render size at their own; each level draws with its own stages, released
  once. Memory: the shared blocks do not grow (both sizes stay under 1080p's use of each; table in decomp
  `docs/notes/drs.md`); the added stages take about 39 MiB together outside them.

- FSR Upscaling: on, a frame has its post-processing at 4K, FSR's jitter, and FSR in place of the game's TaaLite. The choice
  goes with the frame as its level does (`native/src/frame_upscale.*`): taken when the world begins the frame, which also raises the
  game's own "level changed" flag, as a new size does; handed over with the frame's settings (`renderer_frame.*`); told
  to the renderer with the frame's number, which the TaaLite pass carries, too (the fork's `renderer/fsrUpscaleSwitch.h`). The
  game has 4K post-processing from level 2 on; 1080p, 900p and 720p have a second main stage for it, and level 1 takes level 2's.
  A `serve` without the menu patches FSR into the run's executable. The renderer frees FSR's own memory
  while it is off. `--fsr-upscale` beside the menu holds until the row is changed.
  `render_stages_test`: over 1,400 frames through the game's own code, FSR switched every 79 and every 3 frames at all seven sizes, the
  stage, the jitter's reach and phases, the flag and the renderer's switch agree in every frame. The three stages have 15.4, 15.2
  and 15.1 MiB of their own, fill no shared block further than the levels do, and lie on none of their level's other textures
  that the game's level 2 does not lie on.
- Where the renderer cannot run FSR, the FSR Upscaling and Frame Generation rows read "Unavailable": on a graphics device that lacks what the
  shaders need, after FSR's setup has failed, and beside DLSS. The renderer answers for each option (`KytyGpuOptionAvailable`), at any
  time; the open menu follows, no frame is prepared for FSR then, a start with it on included, and the saved choice stays. The level has a second row at the same place, and the game's
  own calls make one of the two usable (`OptionsMenu::offer`). `options_menu_test`, `live_option_tests --device-without-fsr`.
- Fixed 12-31, before anyone played with it: the renderer's module did not export `KytyGpuUpscaleFrom`, so FSR chosen in the menu would not have reached it. The tests link a
  stand-in and could not see it. The module's list now comes from its public headers. The switch from the menu into the real renderer has still run nowhere.
- Switched every 8 frames in replays under the validation layer, FSR alone and together with frame generation: frames went on after each
  change, no kind of error beyond the steady runs', the renderer's images back at 2871.6 MiB each time. FSR off costs what it did (149.8 and 149.1 M instructions
  a frame against 149.9 and 153.2) and draws the same targets.
- Graphics memory over changes of size and of FSR: the fork's `shader_recompiler_compute_tests --render-size-changes-only` changes
  between six sets of targets in the same guest memory 24 times; the images held go through the same 11 to 22 MiB in
  every round, so what a size leaves behind goes with the next changes.

### Launcher

Fullscreen, frame generation and motion controls have a switch in the launcher, too. The last change wins: the port's file also
keeps what the launcher said at the last start, and a switch that has changed there since replaces the port's value; else the
port's value stays. A file from before this takes the launcher's word once.

### Tabs

The game's tab bars have the camera, hand and sun painted in and round ends that fit two or three pages only, and neither the
game nor `port-assets` has icons for graphics, display or sound. The menu takes the bar of the game's collection screen instead:
five marks, one lit, for the five pages. Icons would need new textures in the game's format.

Proven by `options_menu_test` (the game's own row code steps the port's rows in both kinds of lists: shown, drawn, saved,
reopened), `output_volumes_test` (the installed runtime plays a tone into a file: 50 % is half of every sample, 0 is silent, no
step beyond the tone's own; rumble apart from it), `sound_categories_test` (the game's own sound engine started and its category
gains read) and `tests.test_options_menu` (links, rows, tab marks, texts in every language, values into the next start, the
launcher's changes).

The two faults were in the level the port writes, and `menu_pages_test` shows both through the game's own scroller and rows on
the built level: after opening and after every turn of a page, both ways, with and without HDR, one page is on the screen, and
every page shows its title.
- The Controls page lay under the pages before it until it was first left. The game draws every page where the level puts it, and
  only the scroller moves it; the port's pages came first, but the game's first page kept its place on the screen. The level now
  places the pages in their order.
- Graphics, Display and Audio had no title. A page's banner is shown by a row that links it, in the game the first; the port's rows
  come from one without the link.

The first start with the render sizes and FSR's jitter ended with "no memory near the game's code" (12-31): the pieces asked the kernel for memory below
2 GiB, which AnyPS5 has reserved by then. They ask the game's libkernel now, which gives it out (`guest::nearMemory`). `serve --check-start` failed on the old library in the
same way and passes; one hidden start then reached the title.

### Seen in the running game

One shared run on 12-31, the menu driven inside Aerial Garden at 4K, looked at by the coordinator, not yet by the user:

- Five pages, one at a time, each with its title and its tab mark. No warning or error of the native pieces.
- FSR Upscaling and Frame Generation switched from the menu; the upscaled and the generated pictures look right, also in films of a walk, one of them
  with generation on.
- 720p, 900p, 1080p and Dynamic through `ctl option`. Fullscreen off and on.
- Graphics memory at 7,607 MB after each of six rounds of size and FSR.
- "1080p" and "Dynamic" touched each other in their row; the page has arrows since.

Not seen:

- Shadow Quality, Grass Shadows and Motion Controls were set, but nobody judged their effect. Grass Shadows could have none in that run: `--preset performance`
  had cut them out of the executable, which it no longer does beside the menu.
- F11 with the menu open, and Dynamic moving its size.
- The arrows on the Display page, and Auto: made after the run.
- Steady pacing with Frame Generation on: the 10 s after switching it on had a standard deviation of 10.3 ms and one gap of 142.7, but also the change itself, three
  4K captures and the menu closing. The one steady second after it: 2.6 ms, longest 21.3.

For the next shared run:

- 10 s of walking with Frame Generation on, without a capture or the menu: the pacing.
- Grass Shadows off and on, by eye.
- The Display page's arrows, and Auto while the window goes from fullscreen to a small one: the size of the `[game]` line.

Left:
- The port's texts are English in every language.
- FSR's output at the window's size and its quality: plan 0023.
- Flowers, small-object size and grass density, once their pieces are native.

## Design

- The game's options menu, in its own look, sound and controls, with the pages a PC game has: Graphics, Display, Audio,
  Controls, and the game's own remaining settings (language, accessibility and the like) kept, none lost.
- Console-only entries that do nothing on a PC leave the menu.
- One owner holds the port's values and saves them outside the install; `play` starts with the saved ones and the menu
  changes the same ones.
- Changed at once: what the native build decides (small objects, small shadow casters, shadow map size, grass
  shadows, later grass and flowers).
- Changed at once too (the user, 12-31): what sizes the game's buffers (render resolution, FSR to 4K).

## Order

1. Decomp: how the options menu is built (code, script or data), what its entries are, how a value is read and saved.
2. One real port option in the game's menu, working and saved: small shadow casters, which the native build already limits.
3. The pages, then the remaining options.

The renderer fork's F10 cheat menu (`src/hybrid/cheats/`) stays what it is; the options do not go there.
