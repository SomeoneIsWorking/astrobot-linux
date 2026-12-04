# Controllers with motion but no other DualSense features

Reported 2026-12-04, Fedora:

> I have these controllers with motion support but that's all, I don't have anything with more
> than motion support so idk if my son will be able to play without other features like adaptive
> triggers or hyptic or mic or whatever else PS5 has

## Question

Can the game be finished with a controller that has buttons, sticks and motion only: no adaptive
triggers, no DualSense haptics, no built-in microphone, possibly no touchpad?

## What is known

- Adaptive triggers and haptics are output to the controller; the game does not read them back.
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
