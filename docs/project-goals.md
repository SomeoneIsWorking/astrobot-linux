# Project goals

Every request of the user with its state: `requests.md`.

## G001: Astro Bot plays well on Linux

Outcome: the AstroHybrid Linux build of Astro Bot plays smoothly on the user's Fedora machine
(Ryzen 7 5700X, RX 6700 XT, 16 GB) and the Ally: a steady 30–40 fps rendered, presented higher
through frame generation, within the machine's RAM (plans 0001, 0002).

The user, 2026-12-04 (Fedora): native 60 fps is not required, 30 to 40 with frame generation will do; less memory use is welcome if
possible.

Success conditions:
- a scenario reaches a given scene with scripted input and measures it the same way every run;
- cost is reported in load-independent units (instructions per present per thread, GPU work counts
  per present) with the run-to-run spread;
- optimisations are measured against that spread before they land.

Non-goals: redistributing the game or the AstroHybrid build.

## G002: A well optimized Astro Bot port

The user, 2026-12-05 (Fedora): the goal is a well optimized port of the game. The earlier wording wrongly tied it to repairing the
existing port; whatever is needed may be done, a port of its own included.

Outcome: Astro Bot runs as a well optimized port on the user's machines. It replaces the earlier
"optimize the game", which tied the work to fixing AstroHybrid. The route is open: tuning
AstroHybrid, or a port of our own (plan 0003).

The user, 2026-12-05 (Fedora): the Fedora PC is the target machine, the Ally is only for testing.

Target: this Fedora PC (Ryzen 7 5700X, RX 6700 XT, 16 GB) is where the game is played; the Ally is
a test machine for measurements. The PC's bound comes first: the command-processor thread
(~35 fps in Aerial Garden), then its GPU. Ally runs measure what does not depend on the machine
(CP instructions per present, draw and pass counts) and GPU costs on a weaker GPU; each change is
also checked on the PC with `tools/measure.py --on pc` on a quiet machine.

The user, 2026-12-05 (Fedora): parallel work through subagents is fine; 30 fps with frame generation is acceptable, and optimizing on
is welcome.

Direction (the user, 2026-12-28, Fedora, after the renderer stops of issue 0015): more of the game should be ported.
Which parts, and in what order, was not said. The nearest work under way is plan 0024 (solid objects,
prepass and sun shadows past the command processor's thread); the port as a whole is plan 0003. Further parts get plans of their own as they are chosen.

Direction (the user, 2026-12-29, Fedora): more work on Astro Bot, starting with porting parts of the game. The parts and
their order are chosen by measured cost and by what the decomp can prove (plan 0003, "Native pieces").

Direction (the user, 2026-12-29, Fedora, passed on by the coordinating session): port more of the game rather than debug it
as a black box. The game's own code is read in the decomp and whole parts of it are replaced by native code; the native pieces
come before issue 0015 (plan 0003, "Native pieces").

Direction (the user, 2026-12-29, given in the session, device not noted): heavy operations may be taken out of the game or replaced
by lighter or fake ones, and the result need not look the same as the original.

Direction (the user, 2026-12-30, given in the session, device not noted): the time spent weighing and trimming single costs is
wasted; the game is to be ported. Work goes into native code that takes over whole parts of the game, in the order in which
they connect, and a cut to the game's own work comes along with a ported part or not at all.

Direction (the user, 2026-12-30, evening, given in the session, device not noted): what counts is that the game itself becomes
cheap to run. The yardstick is what a good PC port does on this PC: the user expects Ratchet & Clank: Rift Apart to hold
60 fps at 1440p here. Work is judged by how much of a whole frame it takes away, on both the processor and the graphics chip,
in the levels that are played.
