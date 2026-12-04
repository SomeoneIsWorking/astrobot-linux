---
id: 0002
title: 30-40 fps rendered with frame generation, and less RAM
status: open
created: 2026-12-04
---

## Request (2026-12-04, Fedora)

> Other things to note, we don't need to hit 60fps native, we can do 30-40 + frame gen and I don't
> know if it's possible to reduce RAM usage but see what you can do

## Design

1. Frame generation: find what the installed build offers (its `Tools/fsr3`, `Tools/fsr4`), run
   it on Linux, and measure a 30-40 fps rendered cap with it on (`crashsite-idle`, cost per
   rendered present, pacing of the presented frames).
2. RAM: the game holds 6-10 GiB of shared direct memory (`APS5_HOST_IMPORT_MIB=11264`) on a 16 GB
   machine and drops frames when it is swapped back in. Find what owns that memory and what can
   shrink without changing what the game sees; measure RSS and swap per window before and after.

## Request (2026-12-04, Fedora)

> I think it has FSR framgen and FSR resolution so we can do 1080p40 to 4k60 via FSR
