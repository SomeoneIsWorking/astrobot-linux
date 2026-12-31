"""Game-side options: the executable mods a run applies to its run root's copy of the executable.

`serve` and `play` both build their options here and apply them with `apply`, after the game fixes
(`game_fixes`, always on). A preset names a set of mods; a switch given beside a preset replaces
that one setting.
"""

from __future__ import annotations

import argparse
import dataclasses
from dataclasses import dataclass
from fractions import Fraction
from pathlib import Path

from . import fsr_jitter, game_fixes, grass_density, lod_bias, model_thinning, post_size, render_scale, shadows, view_cull


@dataclass(frozen=True)
class GameOptions:
    render_scale: Fraction | None = None
    lod_ratio_bias: float | None = None
    lod_level_bias: int | None = None
    shadow_map_size: int | None = None
    shadow_cascades: int | None = None
    shadow_cull_pixels: int | None = None
    screen_cull_pixels: int | None = None
    draw_distance: float | None = None
    no_grass_shadow: bool = False
    grass_density: Fraction | None = None
    flamingo_flock: Fraction | None = None
    flowers: Fraction | None = None
    fsr_4k: bool = False


# Plan 0007: draws are the PC's bound; these keep distant collectibles and all the grass.
PRESETS = {"none": GameOptions(),
           "performance": GameOptions(screen_cull_pixels=8, shadow_cull_pixels=16, no_grass_shadow=True)}
FIELDS = tuple(field.name for field in dataclasses.fields(GameOptions))


def add_preset_argument(parser: argparse.ArgumentParser, default: str = "none") -> None:
    performance = PRESETS["performance"]
    parser.add_argument("--preset", choices=tuple(PRESETS), default=default,
                        help=f"a set of game mods, applied to the run's copy of the executable (default: {default}); "
                        f"performance: --screen-cull-pixels {performance.screen_cull_pixels} --shadow-cull-pixels "
                        f"{performance.shadow_cull_pixels} --no-grass-shadow (plan 0007)")


def add_switch_arguments(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("--render-scale", type=render_scale.parse_scale, metavar="FRACTION",
                        help="scale the game's render size at every DRS level, e.g. 2/3 (1920x1080 becomes "
                        "1280x720), with its tiled-lighting grid and width ratio, in a session copy of the "
                        "executable; the output stays 3840x2160")
    parser.add_argument("--lod-ratio-bias", type=lod_bias.parse_ratio_bias, metavar="NEGATIVE",
                        help="turn on the game's LOD ratio bias with this value in a session copy of the "
                        "executable: added to each model's whole-model screen ratio before its LOD thresholds "
                        "(not to per-part LODs), e.g. -0.05; also lowers the running maximum ratio other code reads")
    parser.add_argument("--lod-level-bias", type=lod_bias.parse_level_bias, metavar="N",
                        help="turn on the game's LOD level bias: N (1..3) coarser LOD levels, clamped to the "
                        "coarsest, for the whole-model and per-part levels of one of the game's two model "
                        "draw-list jobs")
    parser.add_argument("--shadow-map-size", type=shadows.parse_map_size, metavar="SIZE",
                        help="cap the sun shadow map at SIZE (1024 or 1536, the game's own smaller textures) "
                        "wherever the renderer reads the area's DirShadowMapSize, in a session copy of the executable")
    parser.add_argument("--shadow-cascades", type=shadows.parse_cascades, metavar="N",
                        help="cap the sun shadow cascades at N (1 or 2, from the game's 3) where the renderer "
                        "clamps the area's DirShadowCascadeCap; drops the farthest cascades' caster draws")
    parser.add_argument("--shadow-cull-pixels", type=shadows.parse_cull_pixels, metavar="N",
                        help=f"set the game's ShadowRatioCullingPixelCount to N (1..{shadows.CULL_PIXELS_MAX}), "
                        "replacing the area's value (0, off, by default): shadow casters smaller than about N "
                        "shadow-map texels are culled")
    parser.add_argument("--screen-cull-pixels", type=view_cull.parse_pixels, metavar="N",
                        help=f"turn on the game's screen ratio cull in the camera views (main, depth prepass, "
                        f"cubemap) at N/{view_cull.OUTPUT_HEIGHT} (N 1..{view_cull.PIXELS_MAX}), in a session copy "
                        f"of the executable: model parts smaller than about N pixels of the "
                        f"{view_cull.OUTPUT_HEIGHT}-line output are left out of every pass of those views")
    parser.add_argument("--draw-distance", type=view_cull.parse_distance, metavar="METRES",
                        help=f"turn on the game's view sphere cull in the camera views (main, depth prepass, cubemap) "
                        f"with this radius ({view_cull.DISTANCE_MIN:g}..{view_cull.DISTANCE_MAX:g} m), in a session "
                        "copy of the executable: model instances whose bounds lie wholly farther from the camera are "
                        "left out of every pass of those views")
    parser.add_argument("--no-grass-shadow", action="store_true", default=None,
                        help="leave out the grass caster passes of every sun shadow cascade (OpaqueGrassShadow, "
                        "TransparentGrassShadow) in a session copy of the executable: grass casts no sun shadow")
    parser.add_argument("--grass-density", type=grass_density.parse_density, metavar="FRACTION",
                        help="draw this share of the grass objects, e.g. 1/2 or 2/3, in a session copy of the "
                        "executable: every grass pass, shadows included, leaves out the same objects each frame; "
                        "measure steps report grass items listed per present (1 counts without thinning)")
    parser.add_argument("--flamingo-flock", type=model_thinning.parse_share, metavar="FRACTION",
                        help="draw this share of the far flamingo flock (wildlife_flamingo_far_bg), e.g. 1/2, or 0 "
                        "for none, in a session copy of the executable: the same birds are left out of every pass "
                        "and frame")
    parser.add_argument("--flowers", type=model_thinning.parse_share, metavar="FRACTION",
                        help="draw this share of the flowers and hanging plants (veg_flower_*, veg_hangingplant_*), "
                        "e.g. 1/2, in a session copy of the executable: the same plants are left out of every pass "
                        "and frame")


def add_upscale_argument(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("--fsr-upscale", dest="upscale", action="store_true",
                        help="with our renderer: AMD FSR 3.1 upscaling in place of the game's temporal upscale "
                        "from the render size to 3840x2160, with the game's post-processing at 3840x2160 and its "
                        "jitter widened to FSR's range and phase count in the run's copy of the executable")


def from_args(args: argparse.Namespace, *, menu: bool = False) -> GameOptions:
    """The preset `args.preset` names (none by default), with every switch `args` gives replacing its setting;
    FSR upscaling (`args.upscale`) brings the 4K post path and FSR's jitter. With the options `menu`, FSR and the preset's
    grass shadows stay out of the executable: its rows change them in the running game."""
    options = PRESETS[args.preset] if getattr(args, "preset", None) else GameOptions()
    given = {name: getattr(args, name) for name in FIELDS if getattr(args, name, None) is not None}
    if menu:
        given.setdefault("no_grass_shadow", False)
    return dataclasses.replace(options, **given, fsr_4k=getattr(args, "upscale", False) and not menu)


def apply(executable: Path, options: GameOptions) -> int | None:
    """Applies the game fixes and `options` to `executable` in place; returns the grass counters' guest address."""
    state = game_fixes.apply(executable)
    print(f"game fixes applied: sync state at guest 0x{state:x}", flush=True)
    if options.render_scale is not None:
        sizes = render_scale.scale_executable(executable, options.render_scale)
        print(f"render sizes per DRS level: {list(zip(sizes['width'], sizes['height']))}, "
              f"tiles {list(zip(sizes['tiles_x'], sizes['tiles_y']))}", flush=True)
    if options.fsr_4k:
        post_size.post_at_output(executable)
        phases = fsr_jitter.widen_jitter(executable, post_size.OUTPUT_WIDTH)
        print(f"FSR to 4K: post-processing at 3840x2160 at every DRS level; jitter over the whole render pixel, "
              f"{phases} phases", flush=True)
    if options.lod_ratio_bias is not None or options.lod_level_bias is not None:
        biases = lod_bias.bias_executable(executable, options.lod_ratio_bias, options.lod_level_bias)
        print(f"LOD bias: {biases}", flush=True)
    if options.shadow_map_size is not None:
        textures = shadows.cap_map_size(executable, options.shadow_map_size)
        print(f"sun shadow texture per DirShadowMapSize: {textures}", flush=True)
    if options.shadow_cascades is not None:
        old = shadows.cap_cascades(executable, options.shadow_cascades)
        print(f"sun shadow cascade cap: {old} -> {options.shadow_cascades}", flush=True)
    if options.shadow_cull_pixels is not None:
        shadows.set_cull_pixels(executable, options.shadow_cull_pixels)
        print(f"ShadowRatioCullingPixelCount: {options.shadow_cull_pixels}", flush=True)
    if options.screen_cull_pixels is not None or options.draw_distance is not None:
        radius, ratio = view_cull.set_camera_culls(executable, options.screen_cull_pixels, options.draw_distance)
        print(f"camera view draw distance: {radius} m (0 off), screen ratio: {ratio} (-1 off)", flush=True)
    if options.no_grass_shadow:
        print(f"grass sun shadow passes skipped: {list(shadows.skip_grass_shadows(executable))}", flush=True)
    shares = {name: share for name, share in (("flamingo_flock", options.flamingo_flock),
                                              ("flowers", options.flowers)) if share is not None}
    if shares:
        model_thinning.thin_models(executable, shares)
        print(f"model instances drawn: {', '.join(f'{name} {share}' for name, share in shares.items())}", flush=True)
    if options.grass_density is None:
        return None
    counters = grass_density.thin_grass(executable, options.grass_density)
    print(f"grass density {options.grass_density}: counters at guest 0x{counters:x}", flush=True)
    return counters
