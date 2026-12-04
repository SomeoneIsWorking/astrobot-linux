# Codemap

- `astrobot_probe/__main__.py`: command line; `serve` composes a session, `ctl` is its client, `play` starts the game for the player.
- `astrobot_probe/session.py`: one live game session behind a local HTTP control channel.
- `astrobot_probe/config.py`: where the dump and install are, the launcher's default game settings.
- `astrobot_probe/run_root.py`: the per-session launcher tree, its private save memory, library overlays.
- `astrobot_probe/game.py`: one game process: launch, log capture, frame counter, log waits, stop.
- `astrobot_probe/pad.py`: controller commands for `APS5_PAD_INPUT_FILE` (buttons, sticks, tilt).
- `astrobot_probe/scenario.py`: the steps a session runs (waits, input, pictures, memory, measured windows).
- `astrobot_probe/capture.py`: pictures of the game's own window.
- `astrobot_probe/memory.py`: resident and swapped memory per mapping, zero-page counts.
- `astrobot_probe/watchdog.py`: freeze reports for a running game.
- `astrobot_probe/meter.py`: a measured window: perf per-thread instructions per present, host readings.
- `external/astrobot-decomp/`: the decomp (symbol map `symbols/eboot.csv`, RE notes); guest addresses come from here.
- `external/AnyPS5/`: our AnyPS5 fork; `core/libs/prx/libScePad` holds the pad control (`PadControl`).
- `routes/`: step lists that reach a scene inside a session.
- `tools/install_shortcut.py`: this machine's menu, Desktop and Painted Wall entries for `play`.
- `tools/anyps5_build.py`, `tools/build-image/`: builds the AnyPS5 fork (`external/AnyPS5`) in a Fedora container.
- `docs/probes.md`: how it all works.
