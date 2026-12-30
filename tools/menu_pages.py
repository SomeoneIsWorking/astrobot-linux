"""Writes what the options menu's level says of its pages, for native/tests/menu_pages.cpp.

One line per page in the scroller's order, `page <kind> <x> <HDR only> <list>`, then `title <object>` for each object of its
banner and `row <objects of its Header>` for each of its rows.
"""

from __future__ import annotations

import argparse
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO))

from astrobot_probe import config as game_config  # noqa: E402
from astrobot_probe import options_menu  # noqa: E402

BANNER = "|ui_text_box_single_line_header"


def describe(level: options_menu.Level) -> str:
    objects = {options_menu.identity(item): item for item in level.objects}
    lines = []
    for slot in options_menu.attribute(level.named(options_menu.SCROLLER), "Slots"):
        page = objects[slot.findtext("SelectableList")]
        name = page.findtext("Name")
        kind = "toggle" if page.findtext("Lox") == "ui_selectable_list_toggle" else "plain"
        x = options_menu.attribute(page, "Position").text.split()[0]
        lines.append(f"page {kind} {x} {int(slot.findtext('IsHdr') == 'true')} {name}")
        lines += [f"title {options_menu.identity(item)}" for item in level.below(name)
                  if item.findtext("Name").startswith(name + BANNER)]
        for row in options_menu.attribute(page, "Items").text.split(","):
            header = objects[row].findtext("Attributes/Header") or ""
            lines.append(" ".join(["row", *header.replace(",", " ").split()]))
    return "\n".join(lines) + "\n"


def write(run_folder: Path, target: Path) -> None:
    """The menu as a run gets it, built from the game in `run_folder`."""
    with tempfile.TemporaryDirectory(dir=target.parent) as folder:
        overlays = options_menu.build(run_folder, Path(folder) / "menu")
        target.write_text(describe(options_menu.Level(overlays[str(options_menu.LEVEL)])))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("target", type=Path, help="the file to write")
    write(game_config.load(None, None).run_folder, parser.parse_args().target)


if __name__ == "__main__":
    main()
