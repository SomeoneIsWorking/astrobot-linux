---
id: 0018
title: A release other people can install, listed on RecompLauncher and Quiver
status: open
created: 2026-12-24
---

Raised by the user on 2026-12-24 (Fedora), as a maybe: this version seems faster than AstroHybrid, so it could be listed on the launchers too.

On hold since 2026-12-24 (the user, Fedora): the PC is too busy with other projects. It starts with step 1 below once the PC has room.

## What the records show about speed (Aerial Garden, PC, 1920x1080)

- The installed AstroHybrid for Linux ran at 11 fps because its Linux start never applied the project's own release preset. With the preset the
  same AstroHybrid renderer runs at 31 (issue 0005).
- Our build with the preset, its own profile and the Windows launcher's settings: 34 to 35 fps, about a tenth more. The performance preset
  adds 6.5 % by drawing fewer small objects.
- All of it was measured against the AstroHybrid of 29 November. Version 1.2.41 (10 December) was never compared, and neither was Windows.

## What is missing

1. A comparison with AstroHybrid 1.2.41 on the same route, each at its own default settings. The listing depends on it.
2. A package. There is none: `play` starts the installed AstroHybrid with this project's renderer in its place.
3. Our own setup and launcher (plan 0003). AstroHybrid's launcher and conversion code carry no licence, so they cannot be shipped.
   The renderer and runtime forks are GPL-2.0 and can be, with their source and credit to AstroHybrid, KytyPS5 and AnyPS5.
4. The open graphics hangs (issue 0009) and the shared Ubuntu build image (issue 0015).
5. Windows, which nearly all of AstroHybrid's downloads are for.
