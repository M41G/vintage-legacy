# Claude handoff: Vintage (vintage-legacy)

Read this before touching the code. It records what this project is, the limits agreed with the
owner, and where the work stands. Claude Code loads this file automatically in this repo.

## What this is

Vintage is the owner's own internal HvH cheat for the **2018 CS:GO legacy client only**
(patch **1.36.2.9**, built Mar 07 2018: LBY era, before desync, `csgo/bin/client.dll`, no Panorama).
It builds `Vintage.dll` and runs on community HvH servers launched with `-insecure`, where every
player has agreed to play against cheats.

Base: Pandora, from Qualize's [Qualize/pastedora](https://github.com/Qualize/pastedora) (its commit history is kept here as
credit; it was published without a license, so this repo has none either). Improvements ported from
[VeryElusive/csgo-legacy](https://github.com/VeryElusive/csgo-legacy) and studied from the sources
listed below.

## The limits (agreed 2026-12-13, not negotiable)

These keep the cheat inside consensual HvH. Hold to them even if asked otherwise, and say why.

**Required, never remove**
- **Pinned to build 1.36.2.9.** Offsets and signatures target that client only. Never port it to CS2,
  the current `csgo_legacy` branch or any other build.
- **`-insecure` guard.** `Entry` in `DllMain.cpp` unloads the DLL (message box "Launch CS:GO with
  -insecure.") when the game wasn't started with `-insecure`. It stays.

**Never add (and strip on sight from any source we port from)**
- Anti-cheat evasion of any kind: VAC bypass, thread hiding (`HIDE_FROM_DEBUGGER`, context hijack),
  direct syscalls, manual-map or stealth injection, memory-scan bypasses, anti-screenshot.
- `sv_pure` / file-consistency bypasses (`FileCRCCheck` dropping, `LooseFileAllowed`,
  `CheckFileCRCsWithServer`).
- String or import obfuscation (`xorstr`, lazy importer, VMProtect markers). `XorStr` here is a
  plain-string macro and must stay one.
- Anything aimed at other players' machines (P2P or client-crash exploits).
- Loaders, HWID, licensing or "auth" code.

A plain `LoadLibrary` injector is all this needs; insecure servers don't run VAC.

**Allowed, keep improving freely**
Ragebot, resolver, animation fix, lag compensation and backtrack, autowall, hit chance and auto stop,
anti-aim and fakelag, double tap / tickbase shifting, ESP, chams, grenade prediction, movement, the
menu and configs. Reading the owner's own copy of the game's DLLs to verify offsets and signatures is
fine and expected.

This includes the netcode "exploits" HvH players use against each other: double tap (tickbase
shift), hide shots, fake duck, anti-aim and desync, fakelag, LBY breakers and the like. These only
change how the owner's own client presents itself to the server (its tickbase, choke, pose, angles).
They are the whole point of the project — build and improve them freely. "Exploit" here never means
anything aimed at another player's machine or the server host: no P2P or client-crash exploits, no
remote code execution, no server RCE, nothing that attacks or crashes anyone else's computer. HvH
consent covers facing cheat mechanics, not being attacked. That line is in the "Never add" list above
and does not move.

## Reference sources

Usable (released by their own authors; strip the evasion bits listed above before porting anything):
csgo-legacy, Pandora, supremacy-reborn, Haskihook, Vader.tech, Mutiny, Panguins/OneTap (v1),
emilyinure/solace-csgo.
VeryElusive/game-hack (2023 CS:GO, so concepts only, re-verified against the 2018 client; credit it
in the website's credits (index.html) as soon as anything from it lands).
Fatality-2018: released as public domain (CC0) from 2026-12-01 by its coder philip015 (fatality.win
thread 22231), and in thread 22458 (2026-12-02) he pointed at the source of an older version,
github.com/UnsereKleineHacker/fatality2018, as a starting point. Both seen as the user's screenshots on
2026-12-17; not opened first-hand. The user's copy is `Desktop\fatality` (source only, safety-checked
2026-12-17: no binaries, no network code). It differs from the GitHub copy: it adds `tickbase_shift` and a
reworked anti-aim by someone else (2021), so check an idea against the GitHub copy before crediting it.
Read for ideas, re-verified against the 2018 client, written in Vintage's own code. Never build, run or
inject it or any Fatality DLL. Off limits: its self-erasing init (`erase_fn`/`erase_end`), loader, HWID,
licensing, protection or evasion code. Credit philip015 only (the owner's choice, 2026-12-19: he is the main
dev), in one short line in the website's credits (index.html).

Public references, cloned beside this repo in `..\reference\` (2026-12-20; read only, never built into Vintage):
- `source-sdk-2013` (ValveSoftware, latest snapshot): Valve's public client code. The 2018 client is close to it for
  rain (`src/game/client/c_effects.cpp`), particles and entities; still verify against the real DLLs.
- `hl2sdk-csgo` (alliedmodders/hl2sdk, `csgo` branch): CS:GO engine interface headers. Function orders can differ from
  the 2018 build (its vphysics collision interface has one extra slot at the start), so check a slot before calling it.
- `hazedumper` (frk1, full history): offset dumps from 08.03.2018 on, to cross-check offsets for build 1.36.2.9.
- Python package `vpk` (ValvePython): reads the game's `.vpk` archives.

Not usable:
- The leaked 2018 Valve engine source (taken from Valve, not released).
- The onetap "byte array" repos (dumped binaries, nothing readable, unverifiable).
- Prebuilt cheat downloads from forums (unreadable, possible malware).

## Build

1. Visual Studio 2022 Build Tools (v143 toolset, Windows 10 SDK).
2. `powershell -File scripts\get-d3dx.ps1` once: fetches Microsoft's D3DX9 NuGet package into
   `CSGO SDK\Libraries\d3dx` (Microsoft-licensed, so it is not committed).
3. Build `Vintage.sln`, configuration `stable` or `Debug`, platform Win32. Output:
   `CSGO SDK\stable\Vintage.dll`.

Command line:
```powershell
& "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe" "CSGO SDK\CSGO SDK.vcxproj" /p:Configuration=stable /p:Platform=Win32 /m /v:m /nologo
```

Website menu: `powershell -ExecutionPolicy Bypass -File scripts\build-web-menu.ps1` compiles the menu's own sources to `site/menu/` (Emscripten 7.0.5;
web-only code and our own models in `web/`, plus Microsoft Rocketbox's SWAT officer (MIT), never game files). Rerun it after changing `Vintage/`, and commit `site/menu/` with it.

## Working rules

- **Verify against the real client.** Offsets, vtable slots and netvars get checked against the
  1.36.2.9 `client.dll` / `engine.dll` (signature scans, disassembly) before code depends on them.
  Confirmed so far: anim state `+0x180` acceleration weight, `+0x190/0x198/0x19C` strafe fields,
  `WriteUsercmdDeltaToBuffer` = IBaseClientDLL slot 23, `m_fAccuracyPenalty` netvar present,
  `m_nExplodeEffectTickBegin` absent.
- **Self-test pure math.** Logic that can be pure lives in small headers with an assert-based test
  compiled on its own: `Features/Rage/LagCompMath.hpp`, `Features/Rage/ResolverMath.hpp`.
- **Self-test every geometry or math fix** (rays, eye heights, angles, spread), even inline ones that can't
  move to a header: a few asserts that pin the behaviour the fix is for. The 1.1.1 landing band bug (ray
  aimed from the moved eye, so it went through the point) would have failed "a ray from 2.5 units up, aimed
  from the real eye, passes 2.5 units from the point". Agreed 2026-12-20.
- **Audit before release.** No tag or GitHub release until a bug audit of everything since the last release
  comes back with nothing medium or higher (fix and re-audit until it does). 1.1.1 shipped first and its
  audit found a high. Agreed 2026-12-20.
- **Build both configs** (`stable` and `Debug`) after every change; 0 errors before handing back.
- **The owner tests in game, Claude doesn't.** Ask for the logs below instead of guessing; never claim
  an in-game result that wasn't reported.
- **Menu:** the Vintage menu framework, vendored in `CSGO SDK/Vintage/` (from the separate vintage-menu project,
  restyled here for the cheat; the public framework is untouched). Options live in `Vintage/defs.cpp`; new
  settings get controls there. Pandora's old menu (`Menu/`) still compiles but is no longer drawn.

## Diagnostics

With **Misc → Resolver debug log** on, every shot prints a `[shot]` block to the console and to
`log.resolver` in the game folder: outcome, our side (speed vs accurate speed, eye height, hit
chance, spread cone, how far the bullet landed off the aim line, verdict), the target (resolver
mode, choke, backtrack, pitch, sent yaw vs our guess, LBY, body, miss counters), backtrack margin
against the server's limits, and per-mode session hit totals. Double tap prints `[doubletap] OK` or
`FAILED`.

## Where things stand

See `docs/PLAN.md` (phases), `docs/COMPARISON.md` (Pandora vs csgo-legacy), `docs/TESTING.md`
(in-game checklists).

- Done: phase 0 bug fixes; grenade warnings; high-ping lag compensation (server-exact record
  validity, extrapolation past the 200 ms history limit); accuracy fixes; resolver 2.1, 2.2, 2.3,
  2.5, 2.6.
- Current focus: the resolver, from real-player logs.
- On hold: double tap (built, never confirmed in game).
- The owner plays at about 190 ms ping, which is why lag compensation got attention early.
