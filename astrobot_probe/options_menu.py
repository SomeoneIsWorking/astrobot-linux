"""The port's pages in the game's own options menu.

The menu is level data (decomp docs/notes/options-menu.md). `build` writes copies of the installed game's menu level and text
files with the pages of `port_settings` added, made from the game's own Accessibility page, and more rows on its Camera page;
a run root overlays them. A row's id is the setting's name and a selection's id its value: the native pieces find the rows by them.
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
CAMERA_PAGE = "|ui_selectable_list1"
CAMERA_ROWS = tuple(f"{CAMERA_PAGE}|ui_selectable_list_item_camera_{way}_control_1" for way in ("horizontal", "vertical"))
CAMERA_HEADER = f"{CAMERA_PAGE}|ui_text_box_single_line_header_1|ui_localized_text_1"
GRAY, BLUE = "pasted__ui_selectable_list_bg", "pasted__ui_selectable_list_bg1"
OFF_TEXT, ON_TEXT = (f"pasted__ui_selectable_list_localized_text_{kind}_2" for kind in ("normal", "inverted"))

ROW_HEIGHTS = (5.05, 1.75, -1.79, -5.09)
PAGE_STEP = 40  # between the pages' places, as in the game; the menu opens on the page at 0
# A toggle row's highlight, WIDTH wide for two values, starts at LEFT; its art's middle is CENTRE from its origin.
WIDTH, LEFT, CENTRE = 5.33, -0.185, 2.48

# The tab bars. The game's have an icon painted in for each of its pages; the bar of its collection screen has five marks
# instead, one a step apart. A sixth, for the HDR page, is on a bar of its own.
BAR, SHORT_BAR = "nx_ui_guide_tub_base~~collectible", "nx_ui_guide_tub_base~~counter"
MARK = "nx_ui_guide_tub_item~~collectible_1"
MARKS, BAR_HALF, SHORT_BAR_HALF, BAR_GAP, BUTTON_GAP = 5, 3.2, 2.4, 0.1, 0.9
BAR_ANIMATIONS, MARK_ANIMATIONS = ("idle", "in_vertical", "out"), ("idle", "in", "out")

# The one value of the row that stands in for a setting the renderer cannot offer (native/src/options_menu.h).
UNAVAILABLE = ("unavailable", "Unavailable")

NAMESPACE = uuid.UUID("5d0b7f0e-6d0c-4c43-9b51-3c1a3a0f8a55")


def text_name(*parts: str) -> str:
    return "_".join(("port_options", *parts))


def choice_text(value: str, label: str) -> str:
    """The game's own On and Off come in every language."""
    return f"options_acc_common_{value}" if value in ("on", "off") else text_name("value", re.sub(r"\W", "", label.lower()))


def texts() -> dict[str, tuple[str, str]]:
    """Every text the pages add: its name, its font and the text."""
    result = {}
    for page in PAGES:
        result[text_name(page.name)] = ("nx_option_header", page.header)
        for setting in page.settings:
            result[text_name(setting.name)] = ("nx_option_category", setting.title)
            result[text_name(setting.name, "help")] = ("nx_option_description", setting.help)
            for value, label in setting.choices:
                if value not in ("on", "off"):
                    result[choice_text(value, label)] = ("nx_option_item", label)
    result[choice_text(*UNAVAILABLE)] = ("nx_option_item", UNAVAILABLE[1])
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


def set_height(item: ElementTree.Element, y: float) -> None:
    position = attribute(item, "Position")
    x, _, z = position.text.split()
    position.text = f"{x} {y:g} {z}"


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


def set_values(row: ElementTree.Element, values: list[tuple[str, str, str]]) -> None:
    """The row's selections: the value, and the kind and identity of the object that shows it."""
    selections = attribute(row, "Selections")
    template, last_tail, between = selections[0], selections[-1].tail, selections[0].tail
    selections[:] = []
    for index, (value, link, shown) in enumerate(values):
        selection = copy.deepcopy(template)
        selection.find("Order").text, selection.find("Id").text = str(index), value
        selection.find(link).text, selection.tail = shown, between
        selections.append(selection)
    selections[-1].tail = last_tail


def row_values(setting: Setting, available: bool) -> tuple[str, tuple[tuple[str, str], ...]]:
    """The row's id and choices; one that is not `available` stands in for the setting's own."""
    return (setting.name, setting.choices) if available else (f"{setting.name}_unavailable", (UNAVAILABLE,))


def add_toggle_row(level: Level, page_name: str, setting: Setting, height: float, *, available: bool = True) -> str:
    """A row with all its values side by side."""
    name, choices = row_values(setting, available)
    row, *rest = level.clone([level.named(ROW), *level.below(ROW)], ROW, f"{page_name}|port_option_{name}")
    parts = by_ending(rest)
    row.find("Parent").text = identity(level.named(page_name))
    set_height(row, height)
    attribute(row, "Id").text = name
    attribute(parts["ui_localized_text_title1_2"], "DefinitionName").text = text_name(setting.name)
    attribute(parts["ui_localized_text_description1_2"], "DefinitionName").text = text_name(setting.name, "help")

    scale = min(2 / len(choices), 1)
    left = LEFT + (2 - len(choices) * scale) * WIDTH / 2
    labels, values = [], []
    for index, (value, label) in enumerate(choices):
        middle = left + (index + 0.5) * WIDTH * scale
        art = GRAY if value in ("off", "unavailable") else BLUE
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
        values.append((value, "Bg", identity(highlight)))
    set_values(row, values)
    attribute(row, "SectionTexts").text = ",".join(labels)
    for name in (GRAY, BLUE, OFF_TEXT, ON_TEXT):
        level.objects.remove(parts[name])
    return identity(row)


def add_page(level: Level, page: Page) -> str:
    source, add_row = (CAMERA_PAGE, add_arrow_row) if page.arrows else (PAGE, add_toggle_row)
    name = f"|port_options_{page.name}"
    items = level.clone([level.named(source)], source, name)
    head = [item for item in level.below(PAGE) if "|ui_text_box_single_line_header_2" in item.findtext("Name")]
    items += level.clone(head, PAGE, name)
    items[1].find("Parent").text = identity(items[0])
    attribute(by_ending(items)["ui_localized_text_2"], "DefinitionName").text = text_name(page.name)
    if len(page.settings) > len(ROW_HEIGHTS):
        raise ValueError(f"page {page.name}: only {len(ROW_HEIGHTS)} rows fit")
    rows = []
    for setting, height in zip(page.settings, ROW_HEIGHTS, strict=False):
        if setting.may_lack:
            # Above the row it stands in for: the game's cursor goes up from a row that is taken away.
            rows.append(add_row(level, name, setting, height, available=False))
        rows.append(add_row(level, name, setting, height))
    attribute(items[0], "Items").text = ",".join(rows)
    # A page's banner is shown by the first row.
    first = next(item for item in level.objects if identity(item) == rows[0])
    add_attribute(first, "TitleText", "Header", "Link", ",".join(identity(item) for item in items[1:]))
    return identity(items[0])


def add_arrow_row(level: Level, page_name: str, setting: Setting, height: float, *, available: bool = True) -> str:
    """A row of the Camera page, which has one place for the value, through which the values slide."""
    name, choices = row_values(setting, available)
    source = CAMERA_ROWS[1]  # without a link to the banner, as the first has
    row, *rest = level.clone([level.named(source), *level.below(source)], source, f"{page_name}|port_option_{name}")
    parts = by_ending(rest)
    row.find("Parent").text = identity(level.named(page_name))
    set_height(row, height)
    attribute(row, "Id").text = name
    attribute(parts["ui_localized_text_title1_1"], "DefinitionName").text = text_name(setting.name)
    attribute(parts["ui_localized_text_description1_1"], "DefinitionName").text = text_name(setting.name, "help")
    shown = "ui_selectable_list_localized_text_normal1_1"
    values = []
    for index, (value, label) in enumerate(choices):
        text, = level.clone([parts[shown]], shown, f"value_{index}")
        attribute(text, "DefinitionName").text = choice_text(value, label)
        values.append((value, "Text", identity(text)))
    set_values(row, values)
    for name in (shown, "ui_selectable_list_localized_text_inverted1_1"):
        level.objects.remove(parts[name])
    return identity(row)


def extend_camera_page(level: Level, page: Page) -> None:
    attribute(level.named(CAMERA_HEADER), "DefinitionName").text = text_name(page.name)
    game, port = ROW_HEIGHTS[:len(CAMERA_ROWS)], ROW_HEIGHTS[len(CAMERA_ROWS):]
    if len(page.settings) > len(port):
        raise ValueError(f"page {page.name}: only {len(port)} rows fit below the game's")
    for name, height in zip(CAMERA_ROWS, game, strict=True):
        set_height(level.named(name), height)
    rows = [add_arrow_row(level, CAMERA_PAGE, *row) for row in zip(page.settings, port, strict=False)]
    items = attribute(level.named(CAMERA_PAGE), "Items")
    items.text = ",".join([items.text, *rows])


def add_slots(level: Level, lists: list[str]) -> None:
    """The port's pages come first, as in a PC game."""
    slots = attribute(level.named(SCROLLER), "Slots")
    template = copy.deepcopy(slots[0])
    for index, identifier in enumerate(lists):
        slot = copy.deepcopy(template)
        slot.find("SelectableList").text, slot.find("IsHdr").text = identifier, "false"
        slots.insert(index, slot)


def place_pages(level: Level) -> None:
    """Every page is drawn at its place until the scroller first moves it, so only the first may be on the screen."""
    pages = {identity(item): item for item in level.objects}
    for index, slot in enumerate(attribute(level.named(SCROLLER), "Slots")):
        move(pages[slot.findtext("SelectableList")], PAGE_STEP * index)


def mark_tabs(level: Level, name: str, pages: int) -> None:
    """A mark for each page in place of the icons."""
    tab, bar = level.named(name), level.named(f"{name}|ui_bg")
    slots = attribute(tab, "Slots")
    marks = [level.named(f"{name}|ui_bg|ui_select_tab_{index + 1}") for index in range(len(slots))]
    marks += [level.clone([marks[0]], "ui_select_tab_1", f"port_tab_{index}")[0] for index in range(len(marks), pages)]
    set_model(bar, BAR)
    for mark in marks:
        set_model(mark, MARK)
    for index, item in enumerate(marks[:MARKS]):
        move(item, index - (MARKS - 1) / 2)
    left = right = BAR_HALF
    if pages == MARKS + 1:
        middle = SHORT_BAR_HALF + BAR_GAP / 2
        left = right = middle + BAR_HALF
        move(bar, -middle)
        short, = level.clone([bar], f"{name}|ui_bg", f"{name}|port_bar")
        set_model(short, SHORT_BAR)
        move(short, BAR_HALF + BAR_GAP / 2)
        right = BAR_HALF + BAR_GAP / 2 + SHORT_BAR_HALF
        marks[-1].find("Parent").text = identity(short)
        marks[-1].find("Name").text = f"{name}|port_bar|port_tab_{MARKS}"
        move(marks[-1], 0)
        level.objects.remove(marks[-1])
        level.objects.append(marks[-1])  # after its parent, as everywhere in the level
        backgrounds = attribute(tab, "Backgrounds")
        backgrounds.text = f"{identity(short)},{backgrounds.text}"
    elif pages != MARKS:
        raise ValueError(f"no tab bar for {pages} pages")
    move(level.named(f"{name}|ui_bg_left"), -left - BUTTON_GAP)
    move(level.named(f"{name}|ui_bg_right"), right + BUTTON_GAP)
    template = copy.deepcopy(slots[0])
    slots[:] = []
    for item in marks:
        slot = copy.deepcopy(template)
        slot.find("SelectUiObject").text = identity(item)
        slots.append(slot)


def add_sorted(parent: ElementTree.Element, tag: str, names: list[str]) -> None:
    """Into the sorted run of `tag` in a level's list of what it loads."""
    known = parent.findall(tag)
    first = list(parent).index(known[0])
    added = []
    for name in names:
        item = copy.deepcopy(known[0])
        item.text = name
        added.append(item)
    parent[first:first + len(known)] = sorted([*known, *added], key=lambda item: item.text)


def add_resources(level: Level) -> None:
    resources, references = level.root.find("Resources"), level.root.find("References")
    add_sorted(resources, "TextDefinition", list(texts()))
    add_sorted(resources, "Odx", [f"prein/ui/odx/{model}" for model in (BAR, SHORT_BAR, MARK)])
    add_sorted(references, "OdxAnim", [f"{model}:{name}" for model, names in (
        (BAR, BAR_ANIMATIONS), (SHORT_BAR, BAR_ANIMATIONS), (MARK, MARK_ANIMATIONS)) for name in names])


def write_level(source: Path, target: Path) -> None:
    level = Level(source)
    own = [page for page in PAGES if not page.on_camera_page]
    add_slots(level, [add_page(level, page) for page in own])
    place_pages(level)
    for page in PAGES:
        if page.on_camera_page:
            extend_camera_page(level, page)
    pages = len(attribute(level.named(SCROLLER), "Slots"))
    for name, count in zip(TABS, (pages - 1, pages), strict=True):
        mark_tabs(level, name, count)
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
