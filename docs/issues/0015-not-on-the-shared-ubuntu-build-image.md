---
id: 15
title: The build images are not on the shared Ubuntu 22.04 build image
status: open
created: 2026-12-19
---

# The build images are not on the shared Ubuntu 22.04 build image

The user wants this project's builds on the shared `SomeoneIsWorking/ubuntu-build-image` (22.04);
`tools/kyty-build.Containerfile` and `tools/build-image/Containerfile` are still Fedora 45.

## Blocker

The Kyty image mirrors the PC's Fedora 45 toolchain (clang 23.1.6, FFmpeg 9 headers) so builds on the
Ally match the PC's; 22.04 has neither. AnyPS5 builds only with GCC plus static glibc and libstdc++, and
22.04's GCC 12 is expected to be too old (not built to check).
