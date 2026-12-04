# astrobot-linux

Probes that control and measure Astro Bot (PPSA21567) running natively on Linux through the
AstroHybrid build (AnyPS5 runtime, Kyty renderer). The game, the dump and the AstroHybrid build are
not part of this repository; it drives an installed copy from outside.

```sh
uv run --frozen python -m astrobot_probe --help
uv run --frozen python -m astrobot_probe serve &            # starts the game once
uv run --frozen python -m astrobot_probe ctl route routes/title.json
uv run --frozen python -m astrobot_probe ctl shot title
```

What the probes read and how to compare two runs is in [docs/probes.md](docs/probes.md).

## License

MIT, see [LICENSE](LICENSE).

Built with AI assistance (Claude and other LLMs).

To play: `uv run --frozen python -m astrobot_probe play` starts the game as the AstroHybrid
launcher's Play does, from its settings and on the player's own save.
