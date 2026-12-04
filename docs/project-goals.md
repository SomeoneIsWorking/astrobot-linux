# Project goals

## G001: Astro Bot plays well on Linux

Outcome: the AstroHybrid Linux build of Astro Bot plays smoothly on the user's Fedora machine
(Ryzen 7 5700X, RX 6700 XT, 16 GB) and the Ally: a steady 30–40 fps rendered, presented higher
through frame generation, within the machine's RAM (plans 0001, 0002).

> Other things to note, we don't need to hit 60fps native, we can do 30-40 + frame gen and I don't
> know if it's possible to reduce RAM usage but see what you can do

(the user, 2026-12-04, Fedora)

Success conditions:
- a scenario reaches a given scene with scripted input and measures it the same way every run;
- cost is reported in load-independent units (instructions per present per thread, GPU work counts
  per present) with the run-to-run spread;
- optimisations are measured against that spread before they land.

Non-goals: redistributing the game or the AstroHybrid build.

## G002: A well optimized Astro Bot port of our own

> Well optimized AstroBot port

(the user, 2026-12-05, Fedora, set as the session goal after asking for a port of our own in place of
AstroHybrid, plan 0003)

Outcome: our own port replaces AstroHybrid, built on our decomp repository and on our own runtime and
renderer. It is driven and measured through in-game hooks (plan 0001) and plays smoothly on the
user's machines.
