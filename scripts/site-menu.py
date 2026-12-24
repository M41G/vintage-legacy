# Builds site/menu-data.js, the pages the website's menu preview switches between, from the menu's own control
# tables (CSGO SDK/Vintage/defs.cpp) so the site shows the same rows, ranges and options. Values come from a
# saved Vintage config when one is given, else every row shows 0 or its range's low end / first option / off.
#
#   python scripts/site-menu.py ["path/to/config.cfg"]
#
# Anti-aim is not generated: its cards are built in a loop per condition, and the page in index.html is written
# by hand. Rerun this after changing defs.cpp.
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFS = ROOT / "CSGO SDK" / "Vintage" / "defs.cpp"
OUT = ROOT / "site" / "menu-data.js"

FACTORIES = ("MakePanel", "MakeToggle", "MakeSlider", "MakeDropdown", "MakeMultiSelect", "BindFlags", "BindColor", "MakeColor",
             "MakeText", "MakeAction")
UNITS = {"DEGREES": "\u00b0"}  # named unit constants in defs.cpp
LABELS = {"maps::label": "Use a look for this map"}  # labels the menu fills in at run time
STARTS = {"Strength": 100.0}  # sliders the menu itself starts elsewhere than at 0 or their low end
CATEGORY = {"Rage": "Aimbot", "Weapons": "Aimbot", "Player list": "Aimbot", "Players": "Visuals", "World": "Visuals", "Skins": "Visuals",
            "Misc": "Miscellaneous", "Nades": "Miscellaneous", "Style": "Miscellaneous"}


def split_top(text):
    """Splits at commas outside brackets, braces and strings."""
    parts, depth, current, quoted = [], 0, "", False
    for i, ch in enumerate(text):
        if ch == '"' and text[i - 1] != "\\":
            quoted = not quoted
        elif not quoted and ch in "({[":
            depth += 1
        elif not quoted and ch in ")}]":
            depth -= 1
        if ch == "," and depth == 0 and not quoted:
            parts.append(current.strip())
            current = ""
        else:
            current += ch
    if current.strip():
        parts.append(current.strip())
    return parts


def block_after(source, start):
    """The text between the brace at or after `start` and its partner."""
    open_at = source.index("{", start)
    depth = 0
    for i in range(open_at, len(source)):
        depth += source[i] == "{"
        depth -= source[i] == "}"
        if depth == 0:
            return source[open_at + 1:i]
    raise ValueError("unbalanced block")


def call_args(text, name):
    """The arguments of the first `name(...)` call in text, split at the top level."""
    at = text.index(name + "(") + len(name) + 1
    depth = 1
    for i in range(at, len(text)):
        depth += text[i] == "("
        depth -= text[i] == ")"
        if depth == 0:
            return split_top(text[at:i])
    raise ValueError("unbalanced call")


def string(text):
    m = re.fullmatch(r'"((?:[^"\\]|\\.)*)"', text.strip())
    return m.group(1) if m else None


def number(text):
    return float(text.strip().rstrip("f"))


def read_config(path):
    values, colour_id = {}, None
    if not path:
        return values
    for line in Path(path).read_text(encoding="utf-8", errors="replace").splitlines():
        body = re.sub(r"\s+#(\s.*)?$", "", line).strip()  # a comment, not a colour value's own #
        m = re.fullmatch(r"(\w+)\s*=\s*(.*)", body)
        if not m:
            continue
        key, value = m.group(1), m.group(2).strip()
        if value == "{":
            colour_id = key
        elif key == "primary" and colour_id:
            values[colour_id] = value
            colour_id = None
        elif key != "mode":
            values[key] = value
    return values


def build(config):
    source = DEFS.read_text(encoding="utf-8")
    options = {m.group(1): re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(2))
               for m in re.finditer(r"const char\* const (\w+)\[\]\s*=\s*\{([^}]*)\}", source)}
    options["NOBODY"] = ["Picked player"]  # the player list's names are filled in on a server

    def row(entry, prefix=None):
        """One control table entry as a row, or None for what the site leaves out."""
        name = next((f for f in FACTORIES if f + "(" in entry), None)
        if not name:
            return None
        args = call_args(entry, name)
        ident = string(args[0])
        if ident is None and prefix:  # WeaponControls' id("Name")
            ident = prefix + string(re.search(r'id\((".*?")\)', args[0]).group(1))
        label = string(args[1]) or LABELS.get(args[1].strip(), args[1].strip())  # a label set at run time
        value = config.get(ident)
        out = {"l": label}
        if "Inline(" in entry and name in ("BindColor", "MakeColor"):
            out["inline"] = True
        info = re.search(r'Info\(.*\),\s*\n?\s*("(?:[^"\\]|\\.)*"(?:\s*"(?:[^"\\]|\\.)*")*)\s*\)', entry, re.S)
        if info:
            out["info"] = "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', info.group(1)))
        if name == "MakePanel":  # a row that opens its own rows
            out.update(t="panel", rows=rows_of(args[2].strip()))
        elif name == "MakeToggle":
            out.update(t="toggle", v=value == "true")
        elif name == "MakeSlider":
            low, high = number(args[3]), number(args[4])
            # int sliders: (..., min, max[, unit]); float ones: (..., min, max, decimals[, unit])
            is_unit = lambda text: string(text) is not None or text.strip() in UNITS
            unit_arg = args[5] if len(args) > 5 and is_unit(args[5]) else (args[6] if len(args) > 6 else '""')
            decimals = int(number(args[5])) if len(args) > 5 and not is_unit(args[5]) else 0
            out.update(t="slider", min=low, max=high, dec=decimals, unit=UNITS.get(unit_arg.strip(), string(unit_arg) or ""),
                       v=float(value) if value not in (None, "") else STARTS.get(label, max(low, 0.0)))
        elif name in ("MakeDropdown",):
            # a list filled at run time (the skin lists) has no options to show here
            out.update(t="select", o=options.get(args[3].strip().split("::")[-1], ["Default"]),
                       v=int(value) if value and value.lstrip("-").isdigit() else 0)
        elif name in ("MakeMultiSelect", "BindFlags"):
            names = options[args[-1].strip()]
            picked = [s.strip() for s in value.strip("[]").split(",")] if value else []
            out.update(t="multi", o=names, v=[i for i, n in enumerate(names) if n in picked])
        elif name in ("BindColor", "MakeColor"):
            out.update(t="color", v=value or "#FFFFFFFF")
        elif name == "MakeText":
            out.update(t="text", v=value or "")
        elif name == "MakeAction":
            out.update(t="action")
        return out

    def rows_of(array, prefix=None):
        m = re.search(r"static Control " + array + r"\[\]\s*=", source)
        if not m:
            return []
        result = []
        for entry in split_top(block_after(source, m.end())):
            r = row(entry, prefix)
            if not r:
                continue
            if r.get("inline") and result:  # a colour inlined on the row above: its swatch
                result[-1]["sw"] = r["v"]
            else:
                result.append(r)
        return result

    def groups_of(array):
        m = re.search(r"static Group " + array + r"\[\]\s*=", source)
        cards = []
        for entry in split_top(block_after(source, m.end())):
            fields = split_top(entry.strip()[1:-1])
            if len(fields) < 2 or string(fields[0]) is None:
                continue
            card = {"title": string(fields[0]), "rows": rows_of(fields[1].strip())}
            if len(fields) >= 5 and fields[3].strip() == "&inPicker":
                continue  # the colour picker's own cards
            if len(fields) >= 5:
                card["view"] = fields[4].strip()
            cards.append(card)
        return cards

    pages = {}
    for tab in ("Rage", "Player list", "Players", "World", "Skins", "Misc", "Nades", "Style"):
        array = re.search(r'\{ "' + tab + r'",\s*(\w+),', block_after(source, source.index("static Tab tabs[]"))).group(1)
        cards = groups_of(array)
        page = {"category": CATEGORY[tab], "cards": cards}
        if tab == "Players":  # Enemy / Local / Viewmodel: the picker card is the page tabs
            views = {"VIEW_ENEMY": "Enemy", "VIEW_LOCAL": "Local", "VIEW_VIEWMODEL": "Viewmodel"}
            page["tabs"] = list(views.values())
            page["cards"] = [dict(c, view=views[c["view"]]) for c in cards if c.get("view") in views]
        pages[tab] = page

    # Weapons: one AIMBOT and one OTHER card per weapon type, the type as page tabs
    body = block_after(source, source.index("WeaponCards WeaponControls("))
    aimbot_src, other_src = re.search(r"\{ \{ \{(.*?)\} \}, \{ \{(.*?)\} \} \}", body, re.S).groups()
    prefixes = re.findall(r'WeaponControls\("(\w+)"', source[source.index("static WeaponCards weaponCards"):])
    types = options["WEAPON_TYPE_OPTIONS"]
    cards = []
    for kind, prefix in zip(types, prefixes):
        for title, src in (("AIMBOT", aimbot_src), ("OTHER", other_src)):
            rows = [r for r in (row(e, prefix) for e in split_top(src)) if r]
            if kind == types[0]:  # Default has no "Own settings": every other type falls back to it
                rows = [r for r in rows if r["l"] != "Own settings"]
            cards.append({"title": title, "rows": rows, "view": kind})
    pages["Weapons"] = {"category": "Aimbot", "tabs": types, "cards": cards}
    return pages, options


if __name__ == "__main__":
    pages, options = build(read_config(sys.argv[1] if len(sys.argv) > 1 else None))
    compact = lambda value: json.dumps(value, ensure_ascii=False, separators=(",", ":"))
    OUT.write_text("// Generated by scripts/site-menu.py from the menu's own control tables. Rerun it, don't edit.\n"
                   "window.VINTAGE_MENU = " + compact(pages) + ";\n"
                   "// every option list by its defs.cpp name, for the hand-written Anti-aim page's dropdowns\n"
                   "window.VINTAGE_OPTIONS = " + compact(options) + ";\n", encoding="utf-8")
    for name, page in pages.items():
        print(f"{name}: {len(page['cards'])} cards, {sum(len(c['rows']) for c in page['cards'])} rows")
