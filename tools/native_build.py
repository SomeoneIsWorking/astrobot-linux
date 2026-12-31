"""Builds the native pieces (`native/`) into build/native/astrobot_native.so with Clang.

`--test` then runs the tests of the pieces: the game's own functions, mapped from the installed executable, against the
native ones on the same input. The build and its tests take their own turn in the machine's queue (machine_turn.py).
"""

from __future__ import annotations

import argparse
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO))

from astrobot_probe import config as game_config  # noqa: E402
from astrobot_probe.native_pieces import LIBRARY  # noqa: E402
from tools import machine_turn, menu_pages  # noqa: E402

BUILD = LIBRARY.parent
# Lists of Aerial Garden with the models' files (`ctl record_lists`), where they were recorded.
GARDEN = REPO / "env-assets/display-lists/garden-files.lists"
TESTS = ("contact_shadows_test", "display_list_arrays_test", "display_list_build_test", "display_list_walk_test",
         "draw_layer_test", "draw_packets_test", "draw_requests_test", "far_shadows_test", "half_size_effects_test", "joined_pieces_test",
         "level_choice_test", "level_resume_test", "list_choices_test", "menu_pages_test", "option_commands_test", "options_menu_test",
         "output_volumes_test", "pass_jobs_test", "render_levels_test", "render_stages_test", "respawn_test", "scene_depth_test",
         "shared_materials_test", "shared_poses_test", "shown_levels_test", "small_solids_test", "sound_categories_test", "stage_jobs_test",
         "sun_shadow_size_test")


def build(folder: Path, jobs: int) -> None:
    subprocess.run(["cmake", "-S", str(REPO / "native"), "-B", str(folder), "-G", "Ninja",
                    "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_CXX_COMPILER=clang++"], check=True)
    subprocess.run(["cmake", "--build", str(folder), "--parallel", str(jobs)], check=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--jobs", type=int,
                        help="parallel compile jobs (default: what build_turn.py grants, 8)")
    parser.add_argument("--build", type=Path, default=BUILD, metavar="FOLDER",
                        help="another build folder, for a library beside the one `play` uses (serve --native-file)")
    parser.add_argument("--test", action="store_true", help="compare the pieces with the game's own code afterwards")
    args = parser.parse_args()
    jobs = args.jobs or machine_turn.jobs_granted()
    machine_turn.take(jobs)
    build(args.build, jobs)
    if args.test:
        config = game_config.load(None, None)
        pages = args.build / "menu_pages.txt"
        menu_pages.write(config.run_folder, pages)
        for test in TESTS:
            inputs = {"menu_pages_test": [str(pages)], "small_solids_test": [str(GARDEN)] if GARDEN.is_file() else []}.get(test, [])
            subprocess.run([str(args.build / test), str(config.run_folder / config.variant), *inputs], check=True)


if __name__ == "__main__":
    main()
