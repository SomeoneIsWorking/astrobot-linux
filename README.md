# astrobot-linux

Probes that control and measure Astro Bot (PPSA21567) running natively on Linux through the
AstroHybrid build (AnyPS5 runtime, Kyty renderer). The game, the dump and the AstroHybrid build are
not part of this repository; it drives an installed copy from outside.

```sh
uv run --frozen python -m astrobot_probe --help
uv run --frozen python -m astrobot_probe run scenarios/title.json
```

What the probes read and how to compare two runs is in [docs/probes.md](docs/probes.md).

## License

MIT, see [LICENSE](LICENSE).

Built with AI assistance (Claude and other LLMs).
