# 0012: The picture is blurry on the PC

## Report

> It looks blurry of fedora right now

(the user, 2026-12-05, Fedora PC)

## Cause

The PC's monitor is 3840x2160 at desktop scale 2.5. The game's window is not high-pixel-density, so
its swapchain gets the scaled size (1536x864 fullscreen, 1404x790 for a 1920x1080 window) and KWin
stretches that to the screen: the game's 3840x2160 output is shrunk to 864p and enlarged again.

## Fix

In progress on fork branch `feat/fsr-linux` (`build/wt-fsr`): the window and swapchain at the screen's
real pixel size (plan 0010, "Clean PC result and the display"). Checked by a fullscreen picture at
3840x2160 on the PC.

> Now looks shaper

(the user, 2026-12-05, Fedora, watching the agent's run of the high-DPI build)

## Fixed

Fork 033ca0fa adds `SDL_WINDOW_HIGH_PIXEL_DENSITY` in `WindowContext::InitialWindowFlags`
(`window.cpp`); sizes were already read in pixels. Fullscreen on the PC now presents 3840x2160
buffers (Wayland `create_immed` 3840x2160, 1536x864 before); the user saw it sharper.
