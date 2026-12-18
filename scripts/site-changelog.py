"""Writes site/changelog-data.js from this repo's git history: one entry per commit to the cheat or the
launcher, newest first. Website, README, docs and branding commits are left out.

Run before a push:  python scripts/site-changelog.py
Commit the result as "Site: changelog data".
"""
import json
import pathlib
import re
import subprocess

ROOT = pathlib.Path(__file__).resolve().parent.parent
AUTHOR = "M41G"            # Vintage's own commits; the Pandora history before them is not ours to list
PATHS = ["CSGO SDK", "tools/launcher", "scripts/play.ps1"]  # the cheat and what launches it
# a commit that is about the site, the docs or the name, even where it also touched a line of code
NOT_LISTED = re.compile(r"(Site|README|Docs|AGENTS)\b|.*\bbranding\b")

# The page names no other cheat (the credits do that). Commit messages may, so the lines that do are reworded here,
# old text to new; a point left empty is dropped. A new commit that names one stops the run at OTHER_CHEATS below.
REWORDED = [
    (" after Fatality 2018", " rework"),
    (", as Fatality 2018 does;", ";"),
    ("Fake duck, after Fatality 2018's:", "Fake duck:"),
    ("instead of Pandora's raw writes", "instead of raw writes"),
    ("solace ports, safe points", "Safe points"),
    (" (ideas from emilyinure/solace-csgo):", ":"),
    (" (ideas from VeryElusive/game-hack):", ":"),
    (" names as in Pandora.", " names."),
    ("Techniques studied from supremacy-reborn, Haskihook, Mutiny and csgo-legacy. ", ""),
    ("Vintage and FamilyHook keep the real", "anti-aims keep the real"),
    (", styled after vader.us;", ";"),
    ("instead of Pastedora's menu:", "instead of the old menu:"),
    ("Pastedora's old watermark", "The old watermark"),
    ("Annihilator and FamilyHook signatures:", "Known anti-aim signatures:"),
    ("README credits Jake and FamilyHook's author; RESEARCH.md records FamilyHook's anti-aim.", ""),
    ("Pastedora zeroed temp-entity", "The old code zeroed temp-entity"),
    ("ESP in the onetap-js style:", "ESP: new style with"),
    ("Research notes gain stickrpghook and the FamilyHook search.", ""),
    ("Ported csgo-legacy's animfix and rebuilt", "New animation fix; rebuilt"),
    ("panels after Mikecool's Lua (", "new panels ("),
]
OTHER_CHEATS = re.compile(
    r"fatality|one ?tap|solace|csgo-legacy|pandora|pastedora|supremacy|skeet|gamesense|oversee|elusive|panguins|vader|mutiny"
    r"|neverlose|aimware|game-hack|familyhook|haskihook|stickrpghook|mikecool|\b\w+\.(us|tech|cc|pub)\b", re.I)


def reword(text):
    for old, new in REWORDED:
        text = text.replace(old, new)
    return text.strip()
FIELD, RECORD = "\x1f", "\x1e"
TRAILER = re.compile(r"[\w-]+: .*<\S+@\S+>$")  # Co-Authored-By and the like


def points(body):
    """A commit body as a list of points: each "- " bullet with its wrapped lines, and each other paragraph."""
    out, new_paragraph = [], True
    for line in body.splitlines():
        text = line.strip()
        if not text:
            new_paragraph = True
            continue
        if TRAILER.match(text):
            continue
        if text.startswith(("- ", "* ")):
            out.append(text[2:])
        elif new_paragraph or not out:
            out.append(text)
        else:
            out[-1] += " " + text
        new_paragraph = False
    return out


def kind(subject):
    """Which dot the entry gets. Only what the subject says outright: no guessing at added against changed."""
    return "fix" if re.search(r"\bfix|crash|audit", subject, re.I) else "change"


def commits():
    log = subprocess.run(
        ["git", "-C", str(ROOT), "log", f"--author={AUTHOR}", "--date=format:%Y-%m-%d %H:%M", f"--format={RECORD}%ad{FIELD}%s{FIELD}%b", "--", *PATHS],
        capture_output=True, encoding="utf-8", check=True).stdout
    for record in log.split(RECORD)[1:]:
        when, subject, body = record.split(FIELD, 2)
        date, time = when.split()  # the commit's own clock, 24-hour
        if not NOT_LISTED.match(subject):
            yield {"d": date, "t": time, "s": reword(subject), "k": kind(subject), "b": [p for p in map(reword, points(body)) if p]}


if __name__ == "__main__":
    assert points("- a\n  b\n- c\n\nd\ne\n\nCo-Authored-By: X <x@y.z>") == ["a b", "c", "d e"]
    assert [kind(s) for s in ("Fix the freeze", "Menu: tabs", "ESP and README: audit fixes")] == ["fix", "change", "fix"]
    assert all(NOT_LISTED.match(s) for s in ("Site: icons", "README and site: 1.0.0", "Docs: credits", "Vintage Legacy branding and a site"))
    assert not any(NOT_LISTED.match(s) for s in ("ESP, clan tag and README: audit fixes", "Launcher: redesign to match the menu and site"))
    entries = list(commits())
    named = [text for entry in entries for text in [entry["s"], *entry["b"]] if OTHER_CHEATS.search(text)]
    assert not named, "names another cheat, add a line to REWORDED:\n" + "\n".join(named)
    lines = ",\n".join(json.dumps(entry, ensure_ascii=False, separators=(",", ":")) for entry in entries)
    (ROOT / "site" / "changelog-data.js").write_text(
        "// Generated by scripts/site-changelog.py from the git history. Rerun it, do not edit.\nwindow.VINTAGE_CHANGELOG = [\n" + lines + "\n];\n",
        encoding="utf-8", newline="\n")
    print(f"{len(entries)} commits, {len({entry['d'] for entry in entries})} days")
