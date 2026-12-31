---
id: 26
title: A release players can install, listed on RecompLauncher
status: open, nothing built; the first question is the setup step without AstroHybrid
created: 2026-12-31
---

# A release players can install, listed on RecompLauncher

The user, 12-31 (device not noted): try to publish this port as well, on RecompLauncher for example.

## What stands in the way (read 12-31)

- There is no release. `play` runs from this source tree and needs an installed AstroHybrid Linux build, uv, and two libraries built here.
- AstroHybrid (`imnotsharingmyname/pcportastrobot`) has no licence file. Its NOTICE asks for credit and for the notice to be kept when its
  builds or source are redistributed. That is no licence the rules here accept for copying, and redistributing AstroHybrid is a non-goal (G001).
- What the port itself is made of may be shipped: this repository and the decomp (MIT), and the forks of AnyPS5 and KytyPS5 (GPL-2.0, source public).
- AstroHybrid still does these steps for this port: relinking the player's `eboot.bin` into a Linux program, the variants of it that start without ray
  tracing, the folder it runs in with the system libraries, and the helper that starts it.
- RecompLauncher's rules (`docs/ADD-SUPPORT.md` there): a portable archive, a Linux program for Linux, `recomplauncher.json` at its top, a windowless
  `prepare` step that builds from the player's own decrypted dump and can run again after an update, Play going straight into the game, no self-update.
- Runs were made with one kind of graphics card, AMD with RADV, on this PC and the Ally. NVIDIA and Intel are untested.

## Way

1. **Setup of its own.** The port relinks the player's dump with the relinker of the AnyPS5 fork, makes its own changes to the program from the decomp's
   notes, and lays out the folder. Proof: the result plays like the installed one, with nothing of AstroHybrid on the machine. Each piece AstroHybrid
   patches is either already in the forks, written anew here, or left out and named.
2. **A start without a source tree.** One program with a first-run picker for the dump (skill `first-run-setup`), settings and saves under
   `RECOMPLAUNCHER_DATA` or the port's own folder; the player's existing save is copied, never moved.
3. **Package.** One Linux x64 archive or AppImage, built by one command, with licences, notices, credit to AnyPS5, Kyty and AstroHybrid, and no game data.
   `go_public.py scan` over the repositories and a look through the archive come before the first upload.
4. **Tried as a player.** Hidden, in a clean account: install through RecompLauncher's own steps, setup from the dump, title, a level, a checkpoint, a
   restart.
5. **Published.** A prerelease on this repository first; then the listing. The README and the listing say what is needed (own dump of PPSA21567, version
   01.019.000, memory, a Vulkan 1.3 card) and what is untested.

Not before the resume and the drawing parts of plan 0003 have been seen working in the game: a release carries no part nobody has looked at.
