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
REWORDED = [  # applied in order: a line inside a longer one goes first
    (" (FamilyHook, with Jake's permission)", ""),
    (" (FamilyHook's packet alignment)", ""),
    (": FamilyHook peek and fire ideas, audit fixes", ": peek detection, retro-fire, early stop, audit fixes"),
    ("Fake duck, after Fatality 2018's:", "Fake duck:"),
    (", as Fatality 2018 does;", ";"),
    (" after Fatality 2018", " rework"),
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
    ("importer for the OTC v3 community file v3_helper.data", "importer for v1pix's nade helper file v3_helper.data"),
    ("OTC landing heights", "Imported landing heights"),
    ("Research notes gain stickrpghook and the FamilyHook search.", ""),
    ("Ported csgo-legacy's animfix and rebuilt", "New animation fix; rebuilt"),
    ("panels after Mikecool's Lua (", "new panels ("),
    ("README no longer lists gloves: GloveChanger returns before doing anything.", ""),  # docs, not the cheat
    ("Local animation audit: a pose-parameter", "Local animation: a pose-parameter"),
]
# Subjects that said how the work came about ("audit fixes") or carried a verb where the area goes are given a
# title that says what changed. A new subject with "audit" in it stops the run: add it here.
RETITLED = {
    "Anti-aim: simple cards, distortion rebuilt, Misdirection; audit fixes, Debug page":
        "Anti-aim: simple cards, distortion rebuilt, Misdirection; lag breaker and command limit fixes, Debug page",
    "Resolver, hitscan, autostop: audit fixes, retrack peek, never-sideways target":
        "Resolver, hitscan, autostop: choke count, shot records, head-only learning, retrack peek, never-sideways target",
    "Visuals, menu, unload: audit fixes":
        "Skins, unload restore, menu input, colour picker, ragdolls and crash guards",
    "Ragebot, anti-aim, fake lag: FamilyHook peek and fire ideas, audit fixes":
        "Ragebot, anti-aim, fake lag: peek detection, retro-fire, early stop scan, LBY prediction",
    "Second audit pass: follow-up flag, fake lag latch, Zeus, dropdowns, panel rows, ground ESP":
        "Fixes: double tap follow-up flag, fake lag latch, Zeus, dropdowns, panel rows, ground ESP",
    "ESP, clan tag and README: audit fixes":
        "Visuals: ground items follow the ESP text scale; clan tag resent after leaving a server",
    "Double tap, fake duck and movement: audit fixes":
        "Double tap and fake duck: charge and hand-back fixes, lower fake duck hit chance, avoid walls ignores players",
    "Double tap and anti-aim: Deatomizer removed, automatic miss reaction, audit fixes":
        "Double tap and anti-aim: Deatomizer removed, automatic miss reaction, local animation fixes",
    "Skins, search, heard boxes and lineups: audit fixes":
        "Skins and menu: painted pictures stay loaded, faster pack reader, search, heard box and lineup fixes",
    "Anti-aim, tick shift and movement: audit fixes, lean, avoid walls":
        "Anti-aim, tick shift and movement: server LBY guard, lean, knife charges, avoid walls",
    "Fix audit findings: hit skeleton, miss learning, hand-back, safe points":
        "Fixes: hit skeleton, miss learning, hand-back, safe points",
    "Visuals and menu audit fixes":
        "Visuals and menu: live screen size, beam fade, glow and search result fixes",
    "Gameplay audit fixes: anti-aim, double tap, fakelag, resolver, lag comp":
        "Gameplay fixes: anti-aim, double tap, fakelag, resolver, lag comp",
    "Fix audit batch 1: lag comp latency, prediction, resolver resets":
        "Fixes: lag comp latency, prediction, resolver resets",
    "Fix silent crashes: find shot snapshots by id, not stored iterators":
        "Stability: silent crashes fixed, shot snapshots found by id, not stored iterators",
    "Fix engine crash: drop the event-delay walk written for a later build":
        "Stability: engine crash fixed, the event-delay walk written for a later build is gone",
    "Add play.ps1: launch CS:GO with -insecure at 2560x1600 and inject Vintage":
        "Launcher: play.ps1 launches CS:GO with -insecure at 2560x1600 and injects Vintage",
}
OTHER_CHEATS = re.compile(
    r"fatality|one ?tap|solace|csgo-legacy|pandora|pastedora|supremacy|skeet|gamesense|oversee|elusive|panguins|vader|mutiny"
    r"|neverlose|aimware|game-hack|familyhook|haskihook|stickrpghook|mikecool|\b\w+\.(us|tech|cc|pub)\b", re.I)


def reword(text):
    for old, new in REWORDED:
        text = text.replace(old, new)
    return text.strip()
FIELD, RECORD = "\x1f", "\x1e"
TRAILER = re.compile(r"[\w-]+: .*<\S+@\S+>$|(Co-Authored-By|Signed-off-by|Reviewed-by|Reported-by): ", re.I)  # with or without an address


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
    """Which dot a new commit gets, from what its subject says outright; KINDS overrides it for the history."""
    if re.search(r"\bfix|audit|\bcrash(es|ed)?\b(?! log)", subject, re.I):  # "crash logging" is a feature
        return "fix"
    if re.match(r"(Remove|Drop)\b", subject) or re.search(r"\bremoved\b", subject, re.I):
        return "remove"
    if re.match(r"Add\b", subject) or re.search(r"\bnew\b", subject, re.I):
        return "add"
    return "change"


# Each listed commit read and sorted by what it mostly did (added, fixed, removed or changed), by original subject,
# where kind() above guesses otherwise. A commit that does several goes by its lead.
KINDS = {
    'Load and unload: clean refusal when setup fails, game-thread cleanup, config defaults': 'fix',
    'Visuals: Zeus ring on the nearest enemy, round-start ESP fade, knife remap only when swapped': 'fix',
    'Rage: pre-flick waits for the flick, LBY-fake needs 3 in a row, spawn clears records': 'fix',
    'Skins: server gloves left alone, gloves released on unload, anarchist arm chams': 'fix',
    'Skin changer: instant repaint, gloves, StatTrak kills, rarity colours': 'add',
    'Skins menu: glove previews painted like the game paints glove skins': 'add',
    'Logs: debug output to console, log files or both': 'add',
    'Rage: landing hit chance band works again; default config written safely': 'fix',
    'Configs: ship the tuned default config': 'add',
    'Rage: early stop never ducks, landing band moves the eye, resolver flag misses': 'fix',
    'Visuals: chams through walls, ESP flags, night mode, grenade warnings': 'fix',
    'Rage and movement: landing eye, autostop, forward drops, seed check': 'add',
    'Anti-aim: simple cards, distortion rebuilt, Misdirection; audit fixes, Debug page': 'add',
    'Rage and netcode: shot timing, command limit, eye holds, fake-walk when seen': 'add',
    'Resolver: choke count, velocity on long chokes, close-range eye verdict': 'fix',
    'Launcher: wait for the game to finish starting before injecting': 'fix',
    'Ragebot, anti-aim, fake lag: FamilyHook peek and fire ideas, audit fixes': 'add',
    'Resolver and shot logs: server-record miss check, move-start learning, walk resolver': 'add',
    'Visuals and misc: viewmodel in scope, faster buy bot': 'add',
    'Anti-aim: Never sideways is its own toggle': 'add',
    'Anti-aim: per-enemy anti-brute, never sideways, random breaker delta': 'add',
    'Ragebot: lag-breaker shot window, strafe-curved prediction': 'add',
    'Visuals and menu: ghost shot chams, keybind list restyle, removed rows': 'change',
    'Resolver and anti-aim: stale-LBY feet, no swing on wide enemy misses': 'fix',
    'Ragebot: lag-breaker prediction, early stop creep, rise-only fake duck': 'add',
    'Skins: full-page editor, grade and collection, wear bar, per-weapon chams': 'add',
    'Readers and crash log: bounded pack, texture and model reads': 'fix',
    "Menu: 3D weapon and player previews drawn from the game's own files": 'add',
    'World tint: touch only materials whose file still exists': 'fix',
    'Clan tag: stop the KeyValues flood that got us kicked': 'fix',
    'Visuals: ground item and bomb ESP after Fatality 2018': 'add',
    'Skins: gloves created as CEconWearable': 'fix',
    'Double tap and anti-aim: Deatomizer removed, automatic miss reaction, audit fixes': 'remove',
    'Double tap log: a clock-corrected skipped-extras shift is not a failure': 'fix',
    'Clan tag: dove and "vintage" typed out and back': 'add',
    'Fake duck, hide shots rework, manual tick shift fix, LBY guesses at 120': 'change',
    'Launcher: refuse to inject Vintage twice': 'fix',
    'Hide shots: shift only after the shot command, no knife teleport': 'fix',
    'Visuals and menu: hide shots pill and tooltips, wider fire area, 32 px arrows, world look kept on inject': 'add',
    'Menu and visuals: ESP editor, per-flag settings, skin pictures, panels': 'add',
    'World tint and nade lineups work on renamed maps': 'fix',
    'Ragebot: early stop checks where the body really stops; Default always runs': 'fix',
    'Hide shots': 'add',
    "Resolver: use each enemy's LBY as the server sent it": 'fix',
    'Menu: picture in the Players preview, config load button, Tick shift name': 'add',
    'Menu: Players preview, material settings in the picker, compact configs, skin grid': 'add',
    'Visuals: real/fake arrows, dormant off-screen arrows, thicker badge ring': 'add',
    'Menu: per-map look rows, held binds on save, logo and nade editor fixes': 'add',
    'Tick shift charge starts after a send; avoid walls resets per hop': 'fix',
    'Shot log and resolver: kills counted, unfired shots expired, LBY held': 'fix',
    'Menu: load the last active config on inject': 'add',
    'Launcher: legacy build check, d3dx without the font, -condebug': 'add',
    'Visuals: bomb pill site and heat colour, old bomb timer removed': 'change',
    'Anti-aim: per-enemy miss reactions, fake lag aware real, lean removed': 'change',
    'Launcher: dependency installer, resolution dropdown, credits': 'add',
    'Visuals: glowing nade warnings, nade helper spot tags, Smallest Pixel-7 ESP': 'add',
    'Safe points as real/LBY/fake overlap; ideal tick on the shot command': 'add',
    'Ragebot: early auto stop, game-accurate wall penetration, spread-aware wallbangs': 'add',
    'Menu and visuals: Skins tab, glass theme, logos, per-map world, grenade timers': 'add',
    "Eye position: server's landing/crouch pull, hold fire while pulled, shot log detail": 'add',
    'Animation: land time from layer 5, only when landed during the choke': 'fix',
    'solace ports, safe points, air jump, lineup walker on CS:GO physics': 'add',
    'World visuals (fog, shadows, tint) and quality of life': 'add',
    'Lag comp: whole-second history cutoff, unrounded lerp': 'fix',
    'Ragebot: one min-damage rule, real spread seeds, leg armor': 'fix',
    'Keybinds: toggles decide from the row, config load keeps its values': 'fix',
    'Anti-aim: exact LBY timer, pre-flick, decoys, hit-taken log': 'add',
    'Resolver: in-place choking targets stand, fake-walk guesses from us': 'fix',
    'Nade helper, indicator panels, grenade visuals, unload and crash logging': 'add',
    'Ideal tick: teleport back to the auto peek start after slow-gun shots': 'add',
    'Grenade ESP: badge on flying nades, red "!" when one can reach us': 'add',
    "Vintage menu framework as the cheat's menu": 'add',
    'Hold fire while the landing pose lowers the eye': 'add',
    'Log engine errors with their call stack to log.error': 'add',
    'Shot records: resolve to the aim angles when they fire on the sent tick': 'add',
    'Annihilator anti-aim, on a held key': 'add',
    'Resolver learns from hits; detailed hit log': 'add',
    'Fake-walk resolver': 'add',
    'Walk and air resolvers learn from misses; no shots mid-crouch': 'add',
    'ESP in the onetap-js style: health fade, bold name, new flags': 'change',
    'Detect LBY breakers from layer 3 balance adjust': 'add',
}


def commits():
    log = subprocess.run(
        ["git", "-C", str(ROOT), "log", f"--author={AUTHOR}", "--date=format:%Y-%m-%d %H:%M", f"--format={RECORD}%ad{FIELD}%s{FIELD}%b", "--", *PATHS],
        capture_output=True, encoding="utf-8", check=True).stdout
    for record in log.split(RECORD)[1:]:
        when, subject, body = record.split(FIELD, 2)
        date, time = when.split()  # the commit's own clock, 24-hour
        if not NOT_LISTED.match(subject):
            yield {"d": date, "t": time, "s": reword(RETITLED.get(subject, subject)), "k": KINDS.get(subject) or kind(subject),  # the dot goes by the original
                   "b": [p for p in map(reword, points(body)) if p]}


if __name__ == "__main__":
    assert points("- a\n  b\n- c\n\nd\ne\n\nCo-Authored-By: X <x@y.z>") == ["a b", "c", "d e"]
    assert [kind(s) for s in ("Fix the freeze", "Menu: tabs", "ESP and README: audit fixes", "Skins: no crash on exit",
                              "Nade helper, unload and crash logging", "Remove fake duck", "Visuals: lean removed",
                              "Add play.ps1", "ESP: new flags")] == ["fix", "change", "fix", "fix", "change", "remove", "remove", "add", "add"]
    assert set(KINDS.values()) <= {"add", "fix", "remove", "change"}
    assert reword("Fake duck, after Fatality 2018's: 15") == "Fake duck: 15"
    assert TRAILER.match("Co-authored-by: Someone") and not TRAILER.match("Menu: tabs")
    assert all(NOT_LISTED.match(s) for s in ("Site: icons", "README and site: 1.0.0", "Docs: credits", "Vintage Legacy branding and a site"))
    assert not any(NOT_LISTED.match(s) for s in ("ESP, clan tag and README: audit fixes", "Launcher: redesign to match the menu and site"))
    entries = list(commits())
    named = [text for entry in entries for text in [entry["s"], *entry["b"]] if OTHER_CHEATS.search(text)]
    assert not named, "names another cheat, add a line to REWORDED:\n" + "\n".join(named)
    # nothing private goes on a public page: no address, no local path
    private = [text for entry in entries for text in [entry["s"], *entry["b"]]
               if re.search(r"\S+@\S+\.\w|\b[A-Za-z]:[\\/]|\\Users\\|/Users/", text)]
    assert not private, "would publish an address or a local path:\n" + "\n".join(private)
    vague = [entry["s"] for entry in entries if re.search(r"\baudit", entry["s"], re.I)]
    assert not vague, "says \"audit\", not what changed; add a line to RETITLED:\n" + "\n".join(vague)
    lines = ",\n".join(json.dumps(entry, ensure_ascii=False, separators=(",", ":")) for entry in entries)
    (ROOT / "site" / "changelog-data.js").write_text(
        "// Generated by scripts/site-changelog.py from the git history. Rerun it, do not edit.\nwindow.VINTAGE_CHANGELOG = [\n" + lines + "\n];\n",
        encoding="utf-8", newline="\n")
    print(f"{len(entries)} commits, {len({entry['d'] for entry in entries})} days")
