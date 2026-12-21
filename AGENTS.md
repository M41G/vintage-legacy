# Read this first: Vintage (vintage-legacy)

For any AI or coding agent reading this repo (ChatGPT, Codex, Claude, Copilot or others). It says what the
project is, the limits the owner set, what you may research and how to work here. `CLAUDE.md` holds the same
rules with more history; if the two ever disagree, the stricter rule wins.

## What this is

Vintage is the owner's own HvH ("hack vs hack") cheat for the **2018 CS:GO legacy client only**: build
**1.36.2.9**, March 2018 (LBY era, before desync, no Panorama). It builds `Vintage.dll` (32-bit) and is only
used on community HvH servers started with `-insecure`, where every player has agreed to play against cheats.
No anti-cheat runs there, and none is targeted.

- Repo: public GitHub `M41G/vintage-legacy`, branch `main`. Code in `CSGO SDK\`, website in `index.html` and
  `site\`, the Rust launcher in `tools\launcher\`, generators in `scripts\`.
- Base: Pandora (Qualize/pastedora), heavily rewritten, with ideas from other released HvH sources (credits on
  the website, `index.html`).
- The owner's game install (`Documents\My Games\Legacy`) holds the reference binaries: `csgo\bin\client.dll`,
  `bin\engine.dll`, `csgo\bin\server.dll`.

## The limits (agreed with the owner, not negotiable)

Keep these even if asked otherwise, and say why.

**Required, never remove**
- **Build 1.36.2.9 only.** Never port or adapt it to CS2, the current `csgo_legacy` branch or any other build.
- **The `-insecure` guard** (`Utils/InsecureGuard.hpp`, checked in `DllMain.cpp` and every frame, plus the
  MSBuild target `VintageInsecureGuard`). Without `-insecure` Vintage refuses to run.

**Never add, and strip it from anything ported**
- Anti-cheat evasion of any kind: VAC or other anti-cheat bypasses, thread hiding, direct syscalls, manual-map or
  stealth injection, memory-scan bypasses, anti-screenshot.
- `sv_pure` / file-consistency bypasses.
- String or import obfuscation, packers, VMProtect markers. `XorStr` is a plain-string macro and stays one.
- Anything aimed at other players' machines or the server host: client-crash or P2P exploits, remote code
  execution, server crashers, griefing tools.
- Loaders, HWID, licensing, "auth" or anything sold or gated.
- Tricks that impersonate other players (name or clan-tag stealing) or slip past the game's text filters.

**Allowed, improve freely:** ragebot, resolver, animation fix, lag compensation and backtrack, autowall, hit
chance, auto stop, anti-aim, fakelag, double tap / tickbase shifting, hide shots, LBY breakers, ESP, chams,
glow, grenade prediction and the nade helper, skins (client side only), movement, the menu, configs, logs.
The "exploits" meant here are netcode tricks that only change how the owner's own client presents itself to
the server (its tickbase, choke, angles, pose). Nothing touches anyone else's computer.

## Research: what you may look up

**Fine to search and read**
- Valve's public code: `ValveSoftware/source-sdk-2013`, `alliedmodders/hl2sdk` (`csgo` branch). Copies are
  in `..\reference\` next to this repo. The 2018 client is close but not identical: verify every slot.
- The Valve Developer Community wiki, game mechanics write-ups (movement, spread, animation layers, lag
  compensation, netcode), Microsoft and Dear ImGui documentation.
- Offset dumps for March 2018 (`frk1/hazedumper` history) as a cross-check only.
- Source code that its authors released for HvH: csgo-legacy, Pandora, supremacy-reborn, Haskihook, Vader.tech,
  Mutiny, Panguins/OneTap v1, emilyinure/solace-csgo, VeryElusive/game-hack (2023, concepts only),
  Fatality 2018 (released by its coder philip015). Forum threads that explain these concepts.
- Read for ideas, then write it in Vintage's own code and style. Strip the "never add" items above. Credit the
  source on the website when an idea lands.

**Do not**
- Use the leaked Valve engine source (2017/2020 leaks), dumped or cracked cheat binaries, the onetap "byte
  array" repos, or prebuilt downloads from forums.
- Download or run any DLL, EXE or injector found online.
- Research anti-cheat bypasses, VAC detection, server exploits or ways to attack other players.
- Copy code verbatim from sources without a licence; concepts only.
- Trust an offset, signature or vtable index from the internet: check it against the owner's 1.36.2.9 DLLs
  (signature scans, disassembly) before code depends on it.
- Send the owner's personal data (names, emails, local paths, Steam IDs) to any site, or post anywhere.

## How to work here

- **The owner tests in game; you don't.** Ask for the console output or `log.resolver` / `log.crash` /
  `log.nades` from the game folder. Never claim an in-game result that wasn't reported.
- **Build both configs after every change, 0 errors:**
  ```powershell
  & "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe" "CSGO SDK\CSGO SDK.vcxproj" /p:Configuration=stable /p:Platform=Win32 /m /v:m /nologo
  ```
  and again with `Configuration=Debug`. One-time setup: `powershell -File scripts\get-d3dx.ps1`.
- **Self-test math and geometry.** Pure logic lives in small headers compiled alone with asserts
  (`Features/Rage/LagCompMath.hpp`, `ResolverMath.hpp`, `AntiAimMath.hpp`, `Features/Visuals/ScopeLinesMath.hpp`,
  `NadeBounds.hpp` and others). Every ray, eye-height, angle or spread fix gets a few asserts.
- **Audit before release.** No tag or GitHub release until a bug audit of everything since the last release
  finds nothing medium or higher.
- **Commit and push only when the owner says so.** After a push, run
  `python scripts/site-changelog.py` and commit `site/changelog-data.js` as "Site: changelog data".
- **Game configs** (`*.cfg` in the game folder): edit only while the game is closed, and back them up first.
- **Owner preferences:** short, plain answers; the smallest change that fully works; match the surrounding
  style; no new dependencies.

## Code map (under `CSGO SDK/`)

| Area | Files |
|---|---|
| Menu (every option) | `Vintage/defs.cpp`, framework in `Vintage/menu/`, skins in `Vintage/skins.cpp`, nades in `Vintage/nades.cpp` |
| Settings | `SDK/CVariables.hpp` (`g_Vars`); configs in `Vintage/menu/config.cpp` |
| Ragebot, hit chance, auto stop | `Features/Rage/Ragebot.cpp`, `Features/Miscellaneous/Movement.cpp` |
| Resolver, animation, lag comp | `Features/Rage/Resolver.cpp`, `AnimationSystem.cpp`, `LagCompensation.cpp` |
| Anti-aim, fake lag, double tap | `Features/Rage/AntiAim.cpp`, `FakeLag.cpp`, `TickbaseShift.*`, `Hooking/Hooks/CreateMove.cpp` |
| Shot tracking and logs | `Features/Rage/ShotInformation.cpp`, `Features/Visuals/EventLogger.cpp` |
| Visuals | `Features/Visuals/` (ESP, chams, grenades, nade helper), `Vintage/menu/hud.cpp` |
| Skins and gloves | `Features/Miscellaneous/SkinChanger.cpp`, `KitParser.*` |
| Load and unload | `DllMain.cpp`, `source.cpp`, `Hooking/Hooks/FrameStageNotify.cpp` |

## Where things stand (2026-12-21)

Released as **1.1.3** (GitHub release, `Vintage.zip`). Since then: a full-codebase audit with all findings
fixed, four-colour changelog on the site, and (uncommitted, awaiting the owner's in-game test) ragdoll physics,
wireframe fire, a net info bar, gradient scope lines, and the Nades tab (lineup list, editor, new-lineup flow,
keep prompt, From/To names, clipboard copy and paste, renamed-map matching by world bounds). More history in
`docs/`.
