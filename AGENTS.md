# Handoff: Vintage (vintage-legacy)

For any coding agent picking up this repo. `CLAUDE.md` holds the same project rules; this file adds
where the work stands as of 2026-12-15. Read both before changing anything.

## What this is

Vintage is the owner's own HvH cheat for the **2018 CS:GO legacy client only** (build **1.36.2.9**,
March 2018: LBY era, before desync, no Panorama). It builds `Vintage.dll` (x86) and runs only on community
HvH servers started with `-insecure`, where every player has agreed to play against cheats.

- Repo: private GitHub `M41G/vintage-legacy`, branch `main`.
- Local tree: the repository root, code in `CSGO SDK\`.
- Base: Pandora, made by Jake (FamilyHook) and passed on by Drew, published as Qualize/pastedora (supremacy-family), with ideas ported from VeryElusive/csgo-legacy and others
  (see the website's credits in index.html).
- Game install used for testing: the 1.36.2.9 client folder, for example `Documents\My Games\Legacy` (its `csgo/bin/client.dll` and
  `bin/engine.dll` are the reference binaries for offsets and signatures).

## The limits (agreed with the owner, not negotiable)

Keep these even if asked otherwise, and say why.

**Required, never remove**
- **Build 1.36.2.9 only.** Never port to CS2, the current `csgo_legacy` branch or any other build.
- **The `-insecure` guard**, in three layers: `Utils/InsecureGuard.hpp` (checked in `DllMain.cpp` at
  injection and every frame in `Present.cpp`), the MSBuild target `VintageInsecureGuard`, and the Claude
  hook `.claude/hooks/insecure-guard.ps1`. Without `-insecure` the game closes.

**Never add (strip it from anything ported)**
- Anti-cheat evasion of any kind: VAC bypass, thread hiding, direct syscalls, manual-map or stealth
  injection, memory-scan bypasses, anti-screenshot.
- `sv_pure` / file-consistency bypasses.
- String or import obfuscation. `XorStr` here is a plain-string macro and must stay one.
- Anything aimed at other players' machines or the server host: no P2P or client-crash exploits, no RCE.
- Loaders, HWID, licensing or auth code.

**Allowed, improve freely:** ragebot, resolver, animation fix, lag compensation, autowall, hit chance,
auto stop, anti-aim, fakelag, double tap / tickbase shifting, hide shots, fake duck, ESP, chams, grenade
prediction, movement, menu, configs. The HvH "exploits" meant here are netcode tricks that only change
how the owner's own client presents itself to the server (tickbase, choke, angles, pose).

**Sources.** Usable for ideas (author-released): csgo-legacy, Pandora, supremacy-reborn, Haskihook,
Vader.tech, Mutiny, Panguins/OneTap v1, solace-csgo, VeryElusive/game-hack (2023, concepts only; credit in
website credits (index.html) once anything lands). Fatality-2018 (CC0 from 2026-12-01 per philip015's fatality.win posts; source of an
older version at UnsereKleineHacker/fatality2018, user's copy in Desktop\fatality; ideas only, never build or run
it; nothing from its self-erasing init/loader/HWID/licensing/protection; credit philip015, DucaRii and Jewls in
website credits (index.html) once anything lands). FamilyHook (author allowed study; ideas only, no copied code) and Jake's
Synergy add-on (ideas only; its licensing/loader/patch code is off limits). **Not usable:** the leaked 2018
Valve source, the onetap byte-array repos, prebuilt forum downloads, the gamesense-menu
rebuild, any DLL from strangers.

## Working rules

- **The owner tests in game; the agent doesn't.** Ask for logs, never claim an in-game result that
  wasn't reported.
- **Build both configs after every change, 0 errors:**
  ```powershell
  & "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe" "CSGO SDK\CSGO SDK.vcxproj" /p:Configuration=stable /p:Platform=Win32 /m /v:m /nologo
  ```
  and the same with `Configuration=Debug`. Output: `CSGO SDK\stable\Vintage.dll`. One-time setup:
  `powershell -File scripts\get-d3dx.ps1` (fetches Microsoft's D3DX9 package, not committed).
- **Verify against the real client.** Offsets, vtable slots and netvars get checked in the 1.36.2.9
  binaries (signature scans, disassembly with Python + capstone) before code depends on them.
- **Pure math gets a self-test:** small headers compiled alone with asserts (`cl /EHsc /std:c++17`):
  `Features/Rage/ResolverMath.hpp`, `Features/Rage/LagCompMath.hpp`, `Features/Rage/AntiAimMath.hpp`,
  `Features/Miscellaneous/StrafeMath.hpp`.
- **Commit and push only when the owner says so.** Commit messages end with a co-author line for the
  agent that wrote them.
- Owner preferences: short, plain answers; smallest change that fully works; no new dependencies.

## Running it

`scripts/play.ps1` starts the game with `-insecure` at 2560x1600 and injects `Vintage.dll` 5 s later
(plain `LoadLibrary` injector such as `tools/launcher` or `scripts/play.ps1`). Menu key opens
the Vintage menu. Configs are `default.cfg` / `hvh.cfg` in the game folder.

## Code map

| Area | Files (under `CSGO SDK/`) |
|---|---|
| Menu (Vintage framework, vendored, Dear ImGui inside) | `Vintage/defs.cpp` (every option lives here), `Vintage/menu/*` |
| Settings | `SDK/CVariables.hpp` (`g_Vars`) |
| Ragebot, hit chance, auto stop call | `Features/Rage/Ragebot.cpp` |
| Resolver | `Features/Rage/Resolver.cpp`, `ResolverMath.hpp` (guess rotations, bullet-line elimination list) |
| Animation records | `Features/Rage/AnimationSystem.cpp` |
| Lag compensation | `Features/Rage/LagCompensation.cpp` |
| Shot tracking and logs | `Features/Rage/ShotInformation.cpp` |
| Anti-aim (conditions, freestand, Deatomizer) | `Features/Rage/AntiAim.cpp`, `AntiAimMath.hpp` |
| Movement, auto stop braking, strafer | `Features/Miscellaneous/Movement.cpp`, `StrafeMath.hpp` |
| Double tap | `Hooking/Hooks/CreateMove.cpp` (charge/shot), `Hooking/Hooks/WriteUsercmdDeltaToBuffer.cpp` (shift packet), `Features/Rage/TickbaseShift.*`, check in `Hooking/Hooks/FrameStageNotify.cpp` |
| ESP / fonts | `Features/Visuals/ESP.cpp`, `Renderer/Render.cpp` |

## Diagnostics

With **Misc → Resolver debug log** on:
- every shot prints a `[shot]` block to the console and `log.resolver` in the game folder (our speed and
  spread, the target's resolver mode, angles, misses, backtrack margin, a timing line, and on hits what the
  winning guess was);
- double tap writes a step-by-step trace to the console and `log.doubletap` (charging, holding, shot,
  shift packet, the 16 commands after, server answer, `OK`/`FAILED`).

The short `[Vintage]` event lines always show calc time, ticks waited by reason, and hit confirm time.

## Where things stand (2026-12-15)

**Committed earlier:** resolver work (Deatomizer/FamilyHook handling, bullet-line
elimination, fresh-979 flick test, learn-from-hits), lag-comp wire-0 sim time fixes, accuracy fixes,
lethal body/centre points, auto stop modes with friction-aware braking, the Vintage menu, `play.ps1`.

**Committed 2026-12-15 (`47636e2`), built, untested in game:**
- Anti-aim: per-condition settings (standing, moving, in air, fake-walking, crouching, air crouch; others
  fall back to standing unless overridden), pitch Off uses the view pitch (was returning garbage),
  Deatomizer rework (hidden real with twist, LBY flick kept behind us, fake spins/jitters and is kept
  40° clear of real and LBY), freestanding tests two head distances and caps jitter at ±15°.
- Menu: multi-selects list chosen names with `...`, jitter card only for Jitter yaw, per-card column
  placement, Distortion under Fake-walk, weapon type as an icon grid.
- ESP: text scale 50-300 %, bars and gaps scale too; from 150 % the small text and the name use the
  embedded Pixel Operator 8 (CC0, `Renderer/Textures/pixeloperator8.h`) at 2x/3x of its 8 px grid.
- Logs: timing on `[Vintage]` lines; the detailed double tap trace.

**Untested in game:** everything in `47636e2`, plus bullet-line elimination and the FamilyHook
resolver cases.

**Double tap** is built (charge by sending commands the server drops, hold 14, spend all on the shot;
fast guns get a second shot, slow guns teleport) but has **never been confirmed working**. The indicator
stayed red in the last report. Next step is one test with the `log.doubletap` trace; fix from that.

**Ideas queued:**
- **Ideal tick:** on a charged shot while auto peek is active, spend the charge moving back to the peek
  start (the teleport mode already carries movement in the extra commands). Blocked on double tap working.
- Resolver ideas from the FamilyHook/Synergy study, ranked in the 2026-12-15 research (per-guess server
  foot simulation, break-LC extrapolation along a curved path, stop sweep, learned LBY offset, spotted
  entity foot yaw). Notes in `docs/RESEARCH.md`.

More history: `docs/PLAN.md` (phases), `docs/TESTING.md` (in-game checklists), `docs/COMPARISON.md`,
`docs/RESEARCH.md`.
