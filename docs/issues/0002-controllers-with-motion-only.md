# Controllers with motion but no other DualSense features

Reported 2026-12-04, Fedora:

> I have these controllers with motion support but that's all, I don't have anything with more
> than motion support so idk if my son will be able to play without other features like adaptive
> triggers or hyptic or mic or whatever else PS5 has

## Question

Can the game be finished with a controller that has buttons, sticks and motion only: no adaptive
triggers, no DualSense haptics, no built-in microphone, possibly no touchpad?

## What is known

- Wrong, written 2026-12-04 without checking: "adaptive triggers and haptics are output to the
  controller; the game does not read them back." On 2026-12-06 the frog-glove punch (L2/R2) did not
  fire with a DS4 while our `scePadGetTriggerEffectState` reports an empty state; what the game
  reads is being traced.
- The shipped libScePad reads host controllers through SDL, including their motion sensors, and
  maps the touchpad from the host as well (keyboard and mouse included).
- Not yet checked: which of the user's controllers it is, whether the game needs the microphone
  or touchpad anywhere to progress, and whether SDL motion reaches the game on that controller.

## Check

Plug the controller in during a live session (`docs/probes.md`) with `APS5_PAD_TRACE=1` and read
the `[pad]` lines while tilting it at the crash-site tilt prompt.

## Report (2026-12-04, Fedora)

> I have a controller with gyro that can pair as a DS4
> But it still only has a gyro and no other DS4 capabilities
> It's connected now

Found meanwhile: the installed game logs `input relay: motion sensors not relayed` unless
`ASTROHYBRID_PAD_MOTION=1` (the launcher's "Motion Controls" setting), which the player's launcher
settings did not set; with it the log reads `motion sensors -> host`.

## Report (2026-12-06, Fedora)

> punching doesn't work, can you check?

> not that, L2, R2 punching with gloves

> Also I asked you before to look into things that need other PS5 controller things but ofc you
> had to ruin this again

The 2026-12-04 question was answered with an unchecked assumption instead of the check above. Every
DualSense feature the game calls (trigger effect state, haptics, light bar, touchpad, microphone,
motion) is to be audited from the guest's imports and call sites, each marked as emulated or
missing, with the progress it blocks.

## Audit (2026-12-06, from the executable's imports)

The game imports ten libScePad functions (NIDs in `elf-input/eboot.elf`), plus libSceAudioIn.
Status of each in our libScePad (`external/AnyPS5`); the call sites are not yet decompiled, so which
of them gate progress is open except where noted.

| feature | game calls | ours |
|---|---|---|
| trigger effects | `scePadSetTriggerEffect` | effect relayed to the host pad (DualSense only) |
| trigger effect state | `scePadGetTriggerEffectState` | emulated from the effect and trigger travel since AnyPS5 d30dd3a2b2; was 0, which blocked the glove punch (issue 0014) |
| vibration | `scePadSetVibration` | emulated (host rumble) |
| light bar | `scePadSetLightBar` | emulated (host LED where present) |
| touchpad | `scePadRead` touch data, `scePadGetControllerInformation` | emulated from the host touchpad, keyboard and mouse |
| motion | `scePadRead` sensors, `scePadSetTiltCorrectionState` | emulated from host sensors when `ASTROHYBRID_PAD_MOTION=1` |
| haptics, pad speaker | not libScePad: audio out to the pad | not checked |
| microphone | libSceAudioIn | not checked |

Other imports: `scePadInit`, `scePadOpen`, `scePadClose`. The game imports no other DualSense call.

## Request (2026-12-06, Fedora)

> Please check also the if the game needs anything other than Gyro and adaptive triggers, we have
> gyro and we faked adaptive triggers but it might still need microphone, touch pad or haptics or
> something else we didn't consider
