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

## Findings (2026-12-04)

- The install has no working FSR on Linux: the renderer logs `FSR FG: not built in`, its
  `Docs/LINUX.md` lists FSR 3.1 frame generation as not working (presents 1:1; the generation
  callback can hang the GPU), and the FSR 3.1/4 upscale providers are not staged (they are built
  from AMD's FidelityFX SDK).
- `lsfg-vk` (Vulkan layer, the user's Lossless Scaling DLL, profile `decky-lsfg-vk`, 2x) is
  installed and works with the game: `LSFG_PROCESS=decky-lsfg-vk` loads it and MangoHud counts
  62 presents/s while the game renders 30.
- 2x on the 60 Hz display means 30 rendered, 60 shown; 40 rendered would need a 120 Hz display.
- 4K output (the game's own dynamic-resolution temporal upscale to 3840x2160), 30 cap, lsfg 2x,
  crash site: 30.0 fps p50 and min, GPU busy 65-75 %, hottest thread 57.7 M instructions/frame.
- The player's launcher (`~/.config/astrohybrid/settings.json`) is set to that: Width 3840,
  Height 2160, FpsLimit 30, Fullscreen, ExtraEnv `LSFG_PROCESS=decky-lsfg-vk`; the previous file is
  kept beside it as `settings.json.before-4k30-lsfg`.

## Instruction (2026-12-04, Fedora)

> Btw I didn't mean LSFG-VK for framegen, I thought the port had framegen, you can disable it and
> remove the 30cap

lsfg-vk comes out of the launcher settings (`ExtraEnv`) and the 30 fps cap goes. Frame generation
means the port's own; the installed build has none working on Linux (`FSR FG: not built in`).

## Feedback (2026-12-04, Fedora)

> well we don't need 4k native and just because crash site isn't gpu intensive, doesn't mean the
> rest won't be too

Given after a 4K native measurement read 60 fps (GPU 75 %) at the crash site and 53 fps (GPU 98 %)
at the title. The output resolution is set from heavy scenes, not one quiet one, and the target is a
lower internal resolution upscaled to the display (FSR), not 4K native.

## Instruction (2026-12-04, Fedora)

> If FSR is only for upscale then you can keep it and FSR1 is fine (like gamescope), we can do 1080
> to 4k with FSR1 I think

The game outputs 1920x1080 and FSR 1 (spatial, as gamescope's `-F fsr`) scales it to the 4K
display; FSR 3.1 is not built.

## Instruction (2026-12-04, Fedora)

> But you shouldn't care about these, just work on the game
> And if it works fine then you don't need to do anything

> No I won't play the game right now, I was gonna ask you to add it to Painted Wall and see if if
> launched from Painted Wall, the gyro etc works, Painted Wall already has gamescope btw so it
> doesn't need the wrapper
> You can talk to its agent to get things sorted

No probe features for upscaling. Astro Bot goes into Painted Wall, which runs games in its own
gamescope; check from a Painted Wall launch that motion and the rest of the controller work.

## Instruction (2026-12-04, Fedora)

> You can make a custom harness for the game like launcher and menu things if the ones you got from
> GitHub give you issues

The AstroHybrid Linux launcher has no start-the-game option, so Painted Wall gets our own play
command: it reads the launcher's settings and starts the game the way the launcher does.
