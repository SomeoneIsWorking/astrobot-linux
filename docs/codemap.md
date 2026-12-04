# Codemap

- `astrobot_probe/__main__.py`: command line; composes a run from the modules below.
- `astrobot_probe/config.py`: where the dump and install are, the launcher's default game settings.
- `astrobot_probe/run_root.py`: the per-run launcher tree and its private save memory.
- `astrobot_probe/game.py`: one game process: launch, log capture, frame counter, log waits, stop.
- `astrobot_probe/pad.py`: controller commands for `APS5_PAD_INPUT_FILE`.
- `astrobot_probe/scenario.py`: scenario steps (waits, input, screenshots, measured windows).
- `astrobot_probe/meter.py`: a measured window: perf per-thread instructions per present, host readings.
- `scenarios/`: scenario files. `docs/probes.md`: how it all works.
