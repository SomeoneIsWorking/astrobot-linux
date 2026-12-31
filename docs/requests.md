# What the user has asked for

Every instruction and request the user gave in the working session that began on 2026-12-29, reworded, with its state. Read it before starting
anything: nothing here is put aside without telling the user, and nothing starts that goes against it. A new request is added here first.
Earlier requests are in `project-goals.md`. The device was mostly not noted; the machine is the Fedora PC.

States: **done**, **open** (with what is left), **standing** (a way of working that never ends), **dropped by the agent** (put aside
without the user's word, which was wrong).

## The work, in order

| Date | Asked for | State |
|---|---|---|
| 12-31 | Try to publish the port too, on RecompLauncher for example (device not noted) | **open**, nothing built: plan 0026. First the setup from the player's own dump without AstroHybrid, whose files have no licence |
| 12-31 | Install what has been verified, not necessarily at once (device not noted) | **taken back**: installed 12-31 17:09, replaced by the build of the morning again at 18:35, before anybody had played it, since a level's record was cleared in the save after a resume. The cause was the test save, not the build (issue 0022). Goes in again when a start has shown the save whole after leaving a resumed level |
| 12-31 | Port more of the game: the more of it is ported, the more becomes possible (device not noted) | **standing**: where a feature or fault depends on code of the game that was only read, that code is ported first instead of worked around. Next that way: the way back after a death with the level reset, then texture streaming (plans 0003 and 0025) |
| 12-31 | A resume never gives up and puts the player at the start of the level; it has to arrive at the checkpoint (device not noted) | **standing**, for plan 0025: no time limit in the way back. The proposed fallback is dropped |
| 12-31 | Testing is to need less memory: find a way to run the checks with a smaller footprint (device not noted) | **built**: `serve --memory 4500` keeps the rest of the game in swap, used in five hidden runs. Enough for natural_cave; Aerial Garden crawls with it. Without a limit the game takes 8 to 9 GB |
| 12-31 | Go on porting the game, not hunting for quick gains in frame rate (device not noted) | **open**, first. The night of 12-31 went into frame rate instead, which was the agent's mistake. Frame rate work in progress is finished and landed, nothing new is started. The order of the next parts is in plan 0003 |
| 12-31 | A suspended game is kept on disk and comes back after a restart; openSU offers it only for games that can do it themselves (passed on by the openSU session; device not noted) | **open**: Astro Bot cannot yet and is not offered there. It may follow from the restart at the checkpoint, the next row. Plan 0025 |
| 12-31 | The game saves at checkpoints as well, and both are built whatever the reading finds: the save at checkpoints and resuming from them (device not noted) | **built, not installed**: works in hidden runs. The record cleared after a resume came from a test save made by hand, not from the resume; the way out of a resumed level is still to be shown on a save the game made (issue 0022). Also open: a short dark wait until the ground is sharp. Plan 0025 |
| 12-31 | Resuming from the last checkpoint is good enough, if nothing closer can be had (device not noted) | **built, not installed**: works in hidden runs. The record cleared after a resume came from a test save made by hand, not from the resume; the way out of a resumed level is still to be shown on a save the game made (issue 0022). Also open: a short dark wait until the ground is sharp. Plan 0025 |
| 12-06 | A restart goes straight back into the level, at its last checkpoint | **built, not installed**: works in hidden runs. The record cleared after a resume came from a test save made by hand, not from the resume; the way out of a resumed level is still to be shown on a save the game made (issue 0022). Also open: a short dark wait until the ground is sharp. Plan 0025 |
| 12-30 | The game itself is to be much cheaper to run. This PC should hold it as easily as it holds a good PC port of a 3D platformer: Ratchet & Clank: Rift Apart at 1440p and 60 fps was the example | **open**, behind the port since 12-31. Installed so far: 59 fps at the hourglass gate, where it was 44 before the work of 12-30. Plan 0022 |
| 12-29, 12-30 | Port the game: replace parts of it with native code instead of studying it as a black box or trimming single costs | **open**. Native and played: display list walks, their arrays, the list build, the draw layer. Plan 0003 |
| 12-30 | How far the drawing straight to the PC renderer is (asked by name) | **open**: draws of one material reach the renderer as draws, installed since the evening of 12-30, with no speed gain shown. Sending a whole group as one draw was stopped on 12-30: counted on the recorded frames it saves 10 % of the processor's work at best. Next are the draws that cost most, plan 0022 part 8. Plan 0003 |
| 12-29 | Port options inside the game, in its own options menu, restructured like a PC game's | **open**; it was **dropped by the agent** after a first look on 12-29, without telling the user. Taken up again on 12-30: Graphics, Display, Audio and Controls pages are built. Worked in one run on 12-31, its two first faults gone, and part of every `play` since; the user has not seen it yet. What was not judged: plan 0019 |
| 12-31 | No option in any port may need a restart (through the coordinator) | **built**: every row of the options menu acts at once since 12-31, tested on the game's own code; sizes, FSR, frame generation and fullscreen seen in one run, the rest not. Plan 0019 |
| 12-29 | Render Resolution has Auto, the default, which draws at the window's size (re-harness skill `game-port-structure`; missing here until 12-31) | **built, not yet seen in the game**: 720p, 900p, 1080p, Auto and Dynamic; Auto takes the nearest render level, 1280x720 to 3840x2160. FSR's output at the window's size and its quality are **open**: plan 0023 |
| 12-31 | Menus show the button pictures of the controller in use (through the coordinator) | **dropped** 12-31: the user said the game's own button pictures can stay as they are |
| 12-30 | The suspend test is approved, and may be shorter than ten minutes | **done** 12-31: two minutes suspended in Aerial Garden, back at full pace with sound within a second. Plan 0022 |
| 12-29 | Small animated models far away could change their pose less often | **done** in another form: small models share one pose, installed. Changing it less often is not built. The user does not need the idea recorded if it fails |
| 12-29 | Heavy operations may be removed or replaced by lighter or fake ones, and need not look the same | **standing**; used for the depth prepass, small shadows, hidden models and coarse dust |

## How to work

| Date | Asked for | State |
|---|---|---|
| 12-29, 12-30 (four times) | Prove a change in a small simulation, without running the game | **standing**, and **dropped by the agent** more than once: single costs were counted in game runs on 12-29, the still-frame tests were left aside on 12-30, and a game run that evening stopped at start on a fault the offline shader test shows |
| 12-29 | A measure of how heavy an operation is that does not depend on the game or the machine, or a middle ground; recorded for every project | **done**: `weigh_lists`, and the shared rule in re-harness. For the renderer `cp_replay.py` replays recorded frames; pictures and chip times were added on 12-30 |
| 12-30 | As few full runs of the game as possible | **standing**: one run is left, after every part in it has passed offline |
| 12-30 | A measurement takes 30 seconds at most, never five minutes | **standing** |
| 12-30 | A run has everything switched on that it is meant to show | **standing**, after a five-minute run without the hidden-model cut |
| 12-30 | Do the real work of making the game lighter, not work around it | **standing** |
| 12-30 | Ask for priority on the PC when a run needs it | **done** for the run of 12-30; asked again for the next |
| 12-30 | Keep a subagent working, and send it on when it stops | **standing**: one on joined draws, one on the options menu |
| 12-29 | At most two subagents; hidden runs; builds through the queue | **standing** |
| 12-29 | Keep disk use low: never copy the game, remove build trees and scratch when their work lands | **standing**. The old trees are gone; `wt-clamp`, `wt-rows`, `kyty-next`, `native-next` and `previous` go when the present work lands |
| 12-29 | Everything rests while the user's son plays; his game, install and save are never touched | **standing** |
| 12-29 | Walk a level live only where nothing else can show the defect; no scripted walks | **done**: the scripts are deleted |
| 12-29 | Input made by tests never reaches another program | **standing** |
| 12-29 | In-product text without chatty "you" and "your" | **standing**; it applies to the options menu |
| 12-30 | Instructions are followed as given, and all of them are written down with their state | **standing**; this file |

## Settled

| Date | Asked for | State |
|---|---|---|
| 12-29 | Land or drop the open change in the renderer fork | **done** |
| 12-29 | Issue 0015 waits until a native piece needs it | **done**: a culled list without arguments is left out by the native walks. The issue stays open; the user does not know whether the casino level was finished and is not asked again |
| 12-29 | Build the offline tool that weighs the draw lists | **done**: `weigh_lists` |
| 12-29 | Bug reports with a recording may be too heavy for this game | **done**: plan 0020 is on hold |
| 12-29 | Delete the old replay profile files | **done**, 1.3 GB |
| 12-29 | Read the log of the 2.5 hour session of the user's son and take the worst first | **done** for crashes and the slow stretches (issues 0005 and 0017); the black leaves of issue 0017 are **open** |
| 12-30 | Why a build took so long | **answered**: it had not started. The agent had said the game was still open, from an old check |
