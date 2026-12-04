# astrobot-linux

Facts for agents; rules live in the global instructions.

- Python only, locked: `uv run --frozen python -m astrobot_probe --help`.
- The game runs from the user's install (`~/.config/astrohybrid/settings.json` `GamePath`, install
  `AstroHybrid-Linux` beside it). Never write into the install; each run has its own root under
  `scratch/runs/` (`docs/probes.md`).
- Save snapshots for `--save` live in gitignored `env-assets/saves/<name>/`; `new-game-1` is the
  save right after NEW GAME.
- A run opens the game window on the desktop and needs about 7 GB of RAM; check `free -m` first.
  The user allows closing their desktop apps (Zen and the like) by PID before measured runs (plan 0001).
- Module map: `docs/codemap.md`. State: `docs/project-state.md`. Plans and issues under `docs/`.
- Focused check after a change: `scenarios/title.json` (about 1 minute).
