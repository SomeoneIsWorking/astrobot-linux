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
  fire with a DS4 because our `scePadGetTriggerEffectState` reported an empty state (issue 0014,
  fixed).
- The shipped libScePad reads host controllers through SDL, including their motion sensors, and
  maps the touchpad from the host as well (keyboard and mouse included).
- The controllers: a DualShock 4 over Bluetooth and a Z01 pad pairing as a DS4 with gyro only.
  Microphone and touch pad needs are in the audit below; gyro on the Z01 is issue 0006.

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

## Audit (2026-12-06, from the executable, its call sites and the level data)

Imports named from the NIDs in `Build/RunHybrid/AstroBot.registry.json`; call sites are the
`call` instructions to each import stub in `eboot.elf`; guest addresses and the gameplay behind
them are in the decomp's `docs/notes/input.md` (astrobot-decomp 558b61a). "Ours" is what the
player's `play` runs: our libScePad (`external/AnyPS5`), Kyty's input relay
(`external/KytyPS5/src/hybrid/kytyGpuBridge.cpp`), and the install's own AudioIn, AudioOut and
UserService.

| feature | guest calls (call sites) | gameplay | ours | blocks progress | fix |
|---|---|---|---|---|---|
| trigger effect state | `scePadGetTriggerEffectState`, 96 sites (0xfe3e6c .. 0x6db9858) | frog-glove punch and other gadgets wait on the state a DualSense reports | emulated from the effect and the trigger travel since AnyPS5 d30dd3a2b2 (issue 0014, user-verified) | no longer | done |
| trigger effects | `scePadSetTriggerEffect`, 115 sites | resistance on L2/R2 | relayed to a DualSense; rumble fallback otherwise | no: output | none |
| vibration | `scePadSetVibration` (0xfe9c6c) | rumble | host rumble | no: output | none |
| haptics, pad speaker | `sceAudioOut2PortCreate` x6, `PortGetState` x3 (`os_ppr_audio_out.c`, 0xecc000..0xecf000); `HapticsPipeline.cpp` | audio-driven haptics | install's AudioOut routes pad vibration ports to rumble (`AudioOut2RumbleFromPadFrames`); create failures go to the game's error path (`js` after each call) | no: output; the game runs with sound on the PC | none |
| light bar | `scePadSetLightBar` (0xfe9cc1) | colour | host LED where present; no read-back import | no: output | none |
| controller type | `scePadGetControllerInformation` (0xfe942e) | reads `connected` and the touch pad resolution only; device class and connection type unread | `PAD_DEVICE_CLASS_STANDARD`, local | no: nothing branches on DualSense | none |
| microphone | libSceAudioIn: `HqOpen`/`Open`/`Input`/`Close` (0x1011a90 .. 0x1011df5), `GetSilentState`, `IsPadEmbeddedMic` (0x1012289, 0x1012309, 0x66e674b, 0x66e693b) | blowing: `mic_blower_trigger` in Clock Tower, Giants Garden (`level_mic`), Horror Time (`sub_area_mic`), Graveyard (castle pinwheel platforms), Kratos; PS5 Builder blow steps | install's AudioIn opens a port even with no capture device (silence), never sets the mute bit, and answers `IsPadEmbeddedMic` 0 | not expected: with a port, an unusable mic (muted or not the pad's own) feeds full input (1.0) instead of the level, in every consumer read (0x4b75dce, 0x28114d8, 0x2d54f87, 0x63d8bf5), gated only on bit 31 of the word at player input +0xac (the pad's intercepted bit where else read); this build has no Mic support option (only its text) | none now; check one blower in the running game (below). Returning 1 from `IsPadEmbeddedMic` would switch the game to the host mic, which on this PC has no source but the HDMI output monitor |
| touch pad | `scePadRead` touch data (0xfe9813), `TouchGesture.cpp`; pad +0x300 resolution | touch control types: `BallRollingControlType::kTouchpad` (no shipped level places ball rolling), `LocoRocoPlayerInputType::kTouchpad` (level data does not set it; code default not read), `GyroCalibrationInputType::kTouchpadClick` (calibration off) | DS4: SDL touchpad fingers and click through Kyty (`window.cpp` touchpad events, `TouchPad`) and the relay into libScePad's touch points; keyboard Backspace/Tab and the mouse also press it | not found: no shipped level object sets a touch control type. The Z01 pad has no touch pad | none |
| motion | `scePadRead` sensors and orientation; `scePadSetTiltCorrectionState(handle, 1)` (0xfe9345, failure only logged); no orientation reset import | gyro steering and tilting: hub lifts (`HubBotGroupActionLiftControlType::kGyro` on every placed lift), ship, spring, jetpack, pogo, LocoRoco; calibration prompt off (`prein.xml` `CalibrationInput` None); accelerometer shake only in ball rolling | emulated from host sensors with `ASTROHYBRID_PAD_MOTION=1` (the launcher's Motion Controls, on); Z01 gyro via Painted Wall's virtual DS4 is issue 0006 (open) | no: the game's "Controller Tilt Assist: Replaces the motion sensor function with the left stick." option covers it | issue 0006's check with the Z01 |
| accessibility settings | `sceUserServiceGetAccessibilityTriggerEffect`/`Vibration` (0x2b7aa8, 0x2b7a7f) | system trigger effect and vibration switches | both answer 1 (on) | no | none |
| camera, VR | not imported (no library name in the executable) | none | n/a | no | none |
| mouse | `sceMouseInit`/`Open`/`Read` (0x10a530c .. 0x10a55ab) | not traced | n/a | not found | none |
| trophies, share, remote play, network | libSceNpTrophy2 context and handle calls only (no `Unlock` import), libSceShare, `sceRemoteplayTerminate`, libSceNet | trophies, screenshots, speedrun leaderboards ("A network error has occurred..." only uploads) | stubs | no: no prompt in the game's text requires them | none |

No text in the game asks to connect a DualSense or to calibrate the motion sensor; its
controller-related text is the two accessibility options above and "MOTION SENSOR FUNCTION RESET"
(`ps5_builder_gyro_reset`).

What could stop the player, in order:

1. A mic blower that does not fire by itself. The build has no Mic support option to fall back on
   (report below), so this rests on the unusable-mic path. To check: a session at one blower
   (Graveyard castle pinwheels or Giants Garden `level_mic`), standing in it with no input.
2. Gyro with the Z01 (issue 0006, open): Controller Tilt Assist moves tilting to the left stick.
3. Touch pad with the Z01: none found in the shipped levels; the DS4's touch pad reaches the game.

Open in the decomp: what writes player input +0xac; the Tilt Assist code path;
`LocoRocoPlayerInputType`'s default; the consumers of `TouchGesture`.

## Request (2026-12-06, Fedora)

> Please check also the if the game needs anything other than Gyro and adaptive triggers, we have
> gyro and we faked adaptive triggers but it might still need microphone, touch pad or haptics or
> something else we didn't consider

## Decision (2026-12-06, Fedora)

> I think I can connect a microphone to blow on it, would that work?

> Oh in that case then don't worry about it, I already turned motion assist, I can turn mic assist
> too, I just missed it the last time I checked

The player uses the game's Controller Tilt Assist and Mic support options. The mic blower check in
the running game is dropped; host microphone capture is not wanted.

## Report (2026-12-06, Fedora)

> Look at PC screen, there is no microphone option

The accessibility page (shot `env-assets/play-logs/20261206-183128/menu-40708.png`) lists
Controller Tilt Assist (on), Visual Aid, Camera Assist and Motion Sickness Aid, and no Mic support,
although the game's text has it. The audit's fallback is unproven: what hides the option (a
capability check on the mic, a later patch, a page below) is open, and so is the blower's behaviour
with our AudioIn. The mic check is reopened.

> I did try scrolling, this tab only has these 4 options, the other tab only has camera inverting

Found from the data and the executable (astrobot-decomp 346a9eb, `docs/notes/input.md`): this
build (`contentVersion` 01.019.000) has no Mic support option, so nothing of ours hides it.
- The settings menu is the level `ui_setting`. Its accessibility items are exactly the four
  shown (`ui_selectable_list_item_gyro`, `_visual_support`, `_camera_shake`, `_camera_reset`).
- The executable's only option keys are `gyro_enable`, `visual_support_enable`,
  `camera_shake_reduction_enable` and `camera_reset_enable`.
- The mic text sits unused in the text table beside four other unused options (hold,
  double-push, time limit, photo mode).

No AudioIn, `IsPadEmbeddedMic` or UserService answer can bring the option back. Showing it would
mean adding a menu item and a setting the game's code does not have.

With our answers the blowers should blow by themselves, as the audit's priority list below now
says.
- The install's libSceAudioIn opens a port even with no capture device (`sceAudioInHqOpen`, prx
  0x1a740).
- `GetSilentState` answers 1 without a device and 0 with one. It never sets the 0x4 bit the game
  reads as muted.
- `IsPadEmbeddedMic` answers 0.
- So every consumer takes its unusable-mic path and feeds 1.0, full blowing, whenever bit 31 of
  player input +0xac is clear. Elsewhere that bit is the pad's intercepted flag.
- Still unseen in the running game: what writes +0xac.

## Blower check on the Ally (2026-12-06 18:50-19:01)

The check is not done: neither blower level reached a blower.
- **`ps5_builder_gpu`** (`tools/measure.py --level ps5_builder_gpu`, full data through
  `tools/ally_game_data.py`, no input). It crashes about 1 s after the level starts, before the
  blow step (issue 0016, reproduced with the full data).
- **`time_stopper_ghost_world`** (`-lvl`, the game logs it as `StartLevel horror_time`). Two runs.
  - Both logged `Level has started: time_stopper_ghost_world` with no `LevelDocument` or
    `LoadLevelResources` line for the level.
  - The second run's shots were all the same flat blue frame, from frame 930 to 2282, with the
    stick held forward in between (evidence in
    `env-assets/ally-logs/20261206-micghost2-time_stopper_ghost_world/`).
  - The first run's route waited on the wrong log line, so it took no shots.
  - Astro never appeared, so no walk to the candles or the `sub_area_mic` trigger was possible.

Static, from the executable: the word at player input +0xac is a pad button mask.
- Its reader at 0x66f5a72 tests the same button index against +0xb0 and +0xac with `bt`, and
  stores the results side by side at +0x188 and +0x189.
- Bit 31 of a pad's buttons is `SCE_PAD_BUTTON_INTERCEPTED`. Our libScePad sets it only while the
  IME keyboard dialog holds the pad (`external/AnyPS5/core/libs/prx/libScePad/src/PadState.cpp`,
  `kInterceptedButton`).
- In play the bit is clear, so the `mic_blower_trigger` test at 0x4b75dc7..0x4b75e04 takes the
  full-input path.

A blower blowing on its own in the running game is still not observed.

## Report (2026-12-06, Fedora, Xbox controller)

> Game's main menu is sending constant heavy vibration to my xbox controller

> heavy vibration again

Traced at the title with `APS5_PAD_TRACE=1` (its `[pad]` line now carries the output): `rumble 0/0
audio 255/255 triggers mode 3/3 fallback 128/128`. The game's DualSense haptics audio held the
audio-driven rumble at full. Asked how haptics should feel on a rumble pad: "weaker or no haptic but
I'm not sure". Our libScePad (`PadRumbleEnvelope`) now drives the motors from changes in the haptic
level at half strength, so a steady hum fades within about a second (trace after: `audio 0/0`).
Resistance trigger effects (modes 1, 2, 4, 5) no longer fall back to trigger rumble; vibration
effects (3, 6) still do. The first two attempts were never loaded: `anyps5_build.py libScePad`
links only the unpatched library, and `play` overlays the NID-patched one, which the default build
makes.
