# Project goals

## G001: Astro Bot plays well on Linux

Outcome: the AstroHybrid Linux build of Astro Bot runs at a steady 60 fps on the user's Fedora
machine (Ryzen 7 5700X, RX 6700 XT) and the Ally (plan 0001).

Success conditions:
- a scenario reaches a given scene with scripted input and measures it the same way every run;
- cost is reported in load-independent units (instructions per present per thread, GPU work counts
  per present) with the run-to-run spread;
- optimisations are measured against that spread before they land.

Non-goals: redistributing the game or the AstroHybrid build.
