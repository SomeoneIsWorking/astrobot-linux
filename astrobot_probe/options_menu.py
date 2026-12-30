"""The port's pages in the game's own options menu.

The menu is level data (decomp docs/notes/options-menu.md). `build` writes copies of the installed game's menu level and text
files with the pages of `port_settings` added, made from the game's own Accessibility page; a run root overlays them. A row's
id is the setting's name and a selection's id its value: the native pieces find the rows by them.
"""

from __future__ import annotations

import copy
import re
import uuid
import xml.etree.ElementTree as ElementTree
from pathlib import Path
from xml.sax.saxutils import escape

from .port_settings import PAGES, Page, Setting

LEVEL = Path("app0/data/prein/levels/ui_setting/level.lvx")
TEXTS = Path("app0/data/common/game_text.xml")
DEFINITIONS = Path("app0/data/common/text_definitions.xml")

# In the game's level.
SCROLLER = "|ui_page_scroller"
PAGE = "|ui_selectable_list2_toggle"
ROW = f"{PAGE}|ui_selectable_list_item_visual_support"
TABS = ("|ui_tab", "|ui_tab_hdr")  # without and with the HDR page
SCREEN_ICON = "nx_ui_guide_tub_item~~option_3"
GRAY, BLUE = "pasted__ui_selectable_list_bg", "pasted__ui_selectable_list_bg1"
OFF_TEXT, ON_TEXT = (f"pasted__ui_selectable_list_localized_text_{kind}_2" for kind in ("normal", "inverted"))

ROW_HEIGHTS = (5.05, 1.75, -1.79, -5.09)
PARKED = 120  # the scroller places a page when it turns to it
# A toggle row's highlight, WIDTH wide for two values, starts at LEFT; its art's middle is CENTRE from its origin.
WIDTH, LEFT, CENTRE = 5.33, -0.185, 2.48
TAB = 2.38  # one icon's share of the tab bar
TAB_BASES = {2: "nx_ui_guide_tub_base~~option_2", 3: "nx_ui_guide_tub_base"}
BUTTON_GAP = 0.99

NAMESPACE = uuid.UUID("5d0b7f0e-6d0c-4c43-9b51-3c1a3a0f8a55")
RESTART = "Applied at the next start."


def text_name(*parts: str) -> str:
    return "_".join(("port_options", *parts))


def choice_text(value: str, label: str) -> str:
    """The game's own On and Off come in every language."""
    return f"options_acc_common_{value}" if value in ("on", "off") else text_name("value", label.lower())


def texts() -> dict[str, tuple[str, str]]:
    """Every text the pages add: its name, its font and the text."""
    result = {}
    for page in PAGES:
        result[text_name(page.name)] = ("nx_option_header", page.header)
        for setting in page.settings:
            result[text_name(setting.name)] = ("nx_option_category", setting.title)
            shown = f"{setting.help}\n{RESTART}" if setting.next_start else setting.help
            result[text_name(setting.name, "help")] = ("nx_option_description", shown)
            for value, label in setting.choices:
                if value not in ("on", "off"):
                    result[choice_text(value, label)] = ("nx_option_item", label)
    return result


class Level:
    """The menu's level, its objects found by name."""

    def __init__(self, source: Path) -> None:
        self.root = ElementTree.fromstring(source.read_bytes())
        self.objects = self.root.find("LevelObjects")

    def write(self, target: Path) -> None:
        text = ElementTree.tostring(self.root, encoding="unicode") + "\n"
        target.write_bytes(text.replace("\n", "\r\n").encode())

    def named(self, name: str) -> ElementTree.Element:
        found = [item for item in self.objects if item.findtext("Name") == name]
        if len(found) != 1:
            raise SystemExit(f"the options menu has {len(found)} objects {name}: not the game version the port knows")
        return found[0]

    def below(self, name: str) -> list[ElementTree.Element]:
        return [item for item in self.objects if item.findtext("Name").startswith(f"{name}|")]

    def clone(self, items: list[ElementTree.Element], old: str, new: str) -> list[ElementTree.Element]:
        """Copies of `items` at the end of the level, renamed, their links to each other kept."""
        copies = [copy.deepcopy(item) for item in items]
        links = {}
        for item in copies:
            name = item.find("Name")
            name.text = name.text.replace(old, new)
            links[identity(item)] = str(uuid.uuid5(NAMESPACE, name.text)).upper()
        for item in copies:
            for element in item.iter():
                for source, target in links.items():
                    if element.text and source in element.text:
                        element.text = element.text.replace(source, target)
        self.objects.extend(copies)
        return copies


def identity(item: ElementTree.Element) -> str:
    return item.findtext("Uuid")


def attribute(item: ElementTree.Element, name: str) -> ElementTree.Element:
    found = item.find(f"Attributes/{name}")
    if found is None:
        raise SystemExit(f"{item.findtext('Name')} has no {name}: not the game version the port knows")
    return found


def add_attribute(item: ElementTree.Element, before: str, name: str, kind: str, value: str) -> None:
    attributes, following = item.find("Attributes"), attribute(item, before)
    added = ElementTree.Element(name, {"type": kind})
    added.text, added.tail = value, attributes[0].tail
    attributes.insert(list(attributes).index(following), added)


def move(item: ElementTree.Element, x: float) -> None:
    position = attribute(item, "Position")
    position.text = " ".join([f"{x:.4g}", *position.text.split()[1:]])


def set_model(item: ElementTree.Element, model: str) -> None:
    """`Odx`, with the variation that is part of its name."""
    attribute(item, "Odx").text = model
    variation = item.find("Attributes/OdxVariation")
    if variation is not None:
        item.find("Attributes").remove(variation)
    if "~~" in model:
        add_attribute(item, "Odx", "OdxVariation", "Enum", f"~{model.split('~~')[1]}")


def by_ending(items: list[ElementTree.Element]) -> dict[str, ElementTree.Element]:
    return {item.findtext("Name").rsplit("|", 1)[1]: item for item in items}


def add_row(level: Level, page: Page, setting: Setting, height: float) -> str:
    page_name = f"|port_options_{page.name}"
    row, *rest = level.clone([level.named(ROW), *level.below(ROW)], ROW, f"{page_name}|port_option_{setting.name}")
    parts = by_ending(rest)
    row.find("Parent").text = identity(level.named(page_name))
    position = attribute(row, "Position")
    position.text = f"{position.text.split()[0]} {height:g} 0"
    attribute(row, "Id").text = setting.name
    attribute(parts["ui_localized_text_title1_2"], "DefinitionName").text = text_name(setting.name)
    attribute(parts["ui_localized_text_description1_2"], "DefinitionName").text = text_name(setting.name, "help")

    selections = attribute(row, "Selections")
    template, last_tail, between = selections[0], selections[-1].tail, selections[0].tail
    selections[:] = []
    scale = 2 / len(setting.choices)
    labels = []
    for index, (value, label) in enumerate(setting.choices):
        middle = LEFT + (index + 0.5) * WIDTH * scale
        art = GRAY if value == "off" else BLUE
        highlight, = level.clone([parts[art]], art, f"highlight_{index}")
        move(highlight, middle - CENTRE * scale)
        if scale != 1:
            add_attribute(highlight, "Odx", "Scale", "Vector3", f"{scale:.4g} 1 1")
        text, = level.clone([parts[OFF_TEXT]], OFF_TEXT, f"value_{index}")
        move(text, middle)
        attribute(text, "DefinitionName").text = choice_text(value, label)
        width = attribute(text, "WidthMax")
        width.text = f"{float(width.text) * scale:.0f}"
        labels.append(identity(text))
        selection = copy.deepcopy(template)
        selection.find("Order").text, selection.find("Id").text = str(index), value
        selection.find("Bg").text, selection.tail = identity(highlight), between
        selections.append(selection)
    selections[-1].tail = last_tail
    attribute(row, "SectionTexts").text = ",".join(labels)
    for name in (GRAY, BLUE, OFF_TEXT, ON_TEXT):
        level.objects.remove(parts[name])
    return identity(row)


def add_page(level: Level, page: Page, index: int) -> str:
    head = [item for item in level.below(PAGE) if "|ui_text_box_single_line_header_2" in item.findtext("Name")]
    items = level.clone([level.named(PAGE), *head], PAGE, f"|port_options_{page.name}")
    move(items[0], PARKED + 40 * index)
    attribute(by_ending(items)["ui_localized_text_2"], "DefinitionName").text = text_name(page.name)
    if len(page.settings) > len(ROW_HEIGHTS):
        raise ValueError(f"page {page.name}: only {len(ROW_HEIGHTS)} rows fit")
    rows = [add_row(level, page, *row) for row in zip(page.settings, ROW_HEIGHTS, strict=False)]
    attribute(items[0], "Items").text = ",".join(rows)
    return identity(items[0])


def add_slots(level: Level, lists: list[str]) -> None:
    """The port's pages come first, as in a PC game."""
    slots = attribute(level.named(SCROLLER), "Slots")
    template = copy.deepcopy(slots[0])
    for index, identifier in enumerate(lists):
        slot = copy.deepcopy(template)
        slot.find("SelectableList").text, slot.find("IsHdr").text = identifier, "false"
        slots.insert(index, slot)


def widen_tabs(level: Level, name: str) -> None:
    """One more icon for each page of the port, on a bar put together from the game's bars for two and three."""
    tab, base = level.named(name), level.named(f"{name}|ui_bg")
    slots = attribute(tab, "Slots")
    old = [level.named(f"{name}|ui_bg|ui_select_tab_{index + 1}") for index in range(len(slots))]
    new = [level.clone([old[0]], "ui_select_tab_1", f"port_tab_{page.name}")[0] for page in PAGES]
    for icon in new:
        set_model(icon, SCREEN_ICON)
    icons = new + old
    sizes = [2] * (len(icons) // 2)
    sizes[-1] += len(icons) % 2
    bases = [base, *(level.clone([base], f"{name}|ui_bg", f"{name}|port_bar_{index}")[0]
                     for index in range(1, len(sizes)))]
    start = 0
    for piece, size in zip(bases, sizes, strict=True):
        set_model(piece, TAB_BASES[size])
        move(piece, TAB * (start + (size - len(icons)) / 2))
        for index, icon in enumerate(icons[start:start + size]):
            icon.find("Parent").text = identity(piece)
            icon.find("Name").text = f"{piece.findtext('Name')}|{icon.findtext('Name').rsplit('|', 1)[1]}"
            move(icon, TAB * (index + (1 - size) / 2))
        start += size
    edge = TAB * len(icons) / 2 + BUTTON_GAP
    move(level.named(f"{name}|ui_bg_left"), -edge)
    move(level.named(f"{name}|ui_bg_right"), edge)
    backgrounds = attribute(tab, "Backgrounds")
    backgrounds.text = ",".join([*map(identity, bases[1:]), backgrounds.text])
    for index, icon in enumerate(new):
        slot = copy.deepcopy(slots[0])
        slot.find("SelectUiObject").text = identity(icon)
        slots.insert(index, slot)


def add_resources(level: Level) -> None:
    """A level loads the texts it names in a sorted list."""
    resources = level.root.find("Resources")
    known = [item for item in resources if item.tag == "TextDefinition"]
    first = list(resources).index(known[0])
    added = []
    for name in texts():
        item = copy.deepcopy(known[0])
        item.text = name
        added.append(item)
    resources[first:first + len(known)] = sorted([*known, *added], key=lambda item: item.text)


def write_level(source: Path, target: Path) -> None:
    level = Level(source)
    add_slots(level, [add_page(level, page, index) for index, page in enumerate(PAGES)])
    for name in TABS:
        widen_tabs(level, name)
    add_resources(level)
    level.write(target)


def write_texts(source: Path, target: Path) -> None:
    """The texts at the end of every language of the game's group, in English."""
    text = source.read_text(encoding="utf-8")
    start = text.index("<langs>", text.index("<armadillo>"))
    end = text.index("</langs>", start)
    added = "".join(f"        <{name}>{escape(shown)}</{name}>\n" for name, (_, shown) in texts().items())
    languages, count = re.subn(r"^ {6}</\w+>\n", lambda closing: added + closing[0], text[start:end],
                               flags=re.MULTILINE)
    if count == 0:
        raise SystemExit(f"{source} holds no languages: not the game version the port knows")
    target.write_text(text[:start] + languages + text[end:], encoding="utf-8")


def write_definitions(source: Path, target: Path) -> None:
    text = source.read_bytes().decode()
    own = text.index("<Name>options_acc_common_on</Name>")
    closing = "</Definition>\r\n"
    start, end = text.rindex("\t\t<Definition>", 0, own), text.index(closing, own) + len(closing)
    added = "".join(text[start:end].replace("options_acc_common_on", name).replace("nx_option_item", font)
                    for name, (font, _) in texts().items())
    target.write_bytes((text[:end] + added + text[end:]).encode())


def build(run_folder: Path, target: Path) -> dict[str, Path]:
    """Writes the changed files into `target`; returns them as a run root's overlays."""
    target.mkdir(parents=True)
    overlays = {}
    for name, write in ((LEVEL, write_level), (TEXTS, write_texts), (DEFINITIONS, write_definitions)):
        write(run_folder / name, target / name.name)
        overlays[str(name)] = target / name.name
    return overlays
