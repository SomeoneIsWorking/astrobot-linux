---
id: 0004
title: Guest addresses from the decomp's symbol map
status: open
created: 2026-12-05
---

The port reads guest addresses only from `external/astrobot-decomp/symbols/eboot.csv`, never
from a hand copy. One generator reads the CSV into constants under `build/`, giving each address
in `eboot.elf` space and in the Linux relink's (+0x400000), with the executable's SHA-1 checked
before any address is used.

Hand-written addresses it replaces, in order:

1. The `fixed_1080p` test variant in `env-assets/variants/`, made from a one-off byte patch at
   `drs_apply_level`. A patch tool that takes the site from the symbol map replaces it, if the patch
   is kept at all (issue 0005: no measured gain).
