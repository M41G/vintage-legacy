<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/vintage-logo-dark.svg">
    <img src="assets/vintage-logo.svg" alt="Vintage" width="420">
  </picture>
</p>

<p align="center">
  <b>An internal HvH cheat for the 2018 CS:GO legacy client.</b><br>
  Built on Pastedora, rebuilt for accuracy, and limited to insecure HvH servers by design.
</p>

<p align="center">
  <img alt="CS:GO 1.36.2.9" src="https://img.shields.io/badge/CS%3AGO-1.36.2.9%20(2018)-B5462E">
  <img alt="C++" src="https://img.shields.io/badge/C%2B%2B-latest-2E2E2E?logo=cplusplus&logoColor=white">
  <img alt="Windows x86" src="https://img.shields.io/badge/Windows-x86-B5462E?logo=windows&logoColor=white">
  <img alt="Visual Studio 2022" src="https://img.shields.io/badge/Visual%20Studio-2022-2E2E2E?logo=visualstudio&logoColor=white">
  <img alt="-insecure only" src="https://img.shields.io/badge/servers-%E2%80%91insecure%20only-B5462E">
</p>

---

## What it is

Vintage is a ragebot, resolver, anti-aim and visuals suite for the March 2018 CS:GO client
(patch 1.36.2.9, the LBY era before desync). It injects into the game and plays hack-vs-hack on
community servers where everyone is cheating on purpose.

## Why I built it

The 2018 legacy HvH scene is still running, but most of what's out there is a prebuilt download
you can't read. I wanted my own cheat that I understand line by line, so I took Pastedora as a
base, fixed what was broken, and kept improving it from real match logs.

## Features

- **Ragebot.** Multipoint, autowall, hit chance from the real spread cone, auto stop, per-weapon
  groups (pistols, deagle/R8, rifles, AWP, scout, autos, SMGs, heavies, shotguns), knife and zeus bots.
- **Resolver.** Moving, standing and air modes, LBY flick prediction with a miss cap, last-move LBY,
  freestand, and a standing brute force built around common LBY-breaker deltas.
- **Animation fix.** Choked-tick counting from the alive-loop layer, velocity recovered from the
  server's animation layers, duplicate-packet skipping, and anim-state seeding verified against the
  game binary.
- **Lag compensation.** Record validity that copies the server's own rules, plus extrapolation for
  high-ping players whose shots land past the server's 200 ms history.
- **Anti-aim and fakelag.** Pitch, yaw, LBY breaker (static / twist), freestanding that hides the
  real head behind penetration-checked cover, an exposed fake, and maximum / dynamic / break-LC fakelag.
- **Double tap.** Tickbase shift for fast guns, a teleport-after-shot mode for slow ones (work in progress).
- **Visuals.** ESP, chams (including fake and LBY ghost chams), backtrack chams, grenade warnings that
  predict where every damaging grenade in flight lands and how much it would hurt you.
- **Diagnostics.** A per-shot debug log that says *why* a shot missed: spread, a wall, the resolver,
  or backtrack.

## Scope

Vintage only works on the 2018 client and only on servers started with `-insecure`. That's
deliberate:

- It is pinned to patch 1.36.2.9, and its offsets target that build only.
- It unloads itself if the game wasn't launched with `-insecure`.
- It contains **no anti-cheat evasion**: no VAC bypass, hidden threads, syscalls, manual mapping,
  `sv_pure` bypass or string obfuscation. Code like that was stripped from the base on day one.

The netcode tricks HvH is known for — double tap, hide shots, fake duck, anti-aim, fakelag — only
change how your own client reports itself to the server (tickbase, choke, pose, angles). They affect
nobody else's machine. Vintage has **nothing that targets other players or the server host**: no
P2P or client-crash exploits, no remote code execution, no DoS. It's a cheat for consensual HvH, not
a tool for attacking people.

## Controls

| Action | How |
| --- | --- |
| Open / close the menu | <kbd>Insert</kbd> |
| Load or save a config | Menu → **Configs** |
| Bind a feature | Menu → the feature's key box, then choose hold or toggle |
| Menu size | Misc → **Menu scale** (100 / 125 / 150%) |
| Shot debug log | Misc → **Resolver debug log** (console + `log.resolver` in the game folder) |

## Build from source

Requires the Visual Studio 2022 Build Tools (C++ desktop workload, v143 toolset, Windows 10 SDK).

```powershell
git clone https://github.com/M41G/vintage-legacy.git
cd vintage-legacy
powershell -ExecutionPolicy Bypass -File scripts\get-d3dx.ps1
& "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe" "CSGO SDK\CSGO SDK.vcxproj" /p:Configuration=stable /p:Platform=Win32 /m /v:m /nologo
```

`get-d3dx.ps1` downloads Microsoft's D3DX9 package from NuGet into `CSGO SDK\Libraries\d3dx`. It is
Microsoft-licensed, so it isn't committed here. The DLL lands in `CSGO SDK\stable\Vintage.dll`.

## Running it

1. Start Steam, then the 2018 client windowed or borderless (exclusive fullscreen crashes it):
   ```powershell
   & "path\to\Legacy\csgo.exe" -steam -insecure -windowed -noborder -novid -console
   ```
2. At the main menu, inject `Vintage.dll` with any plain `LoadLibrary` injector (32-bit).
3. Press <kbd>Insert</kbd>, load a config, and join an HvH server.

## Project layout

| Path | What's there |
| --- | --- |
| `CSGO SDK/Features/Rage` | Ragebot, resolver, animation fix, lag compensation, anti-aim, fakelag, double tap |
| `CSGO SDK/Features/Visuals` | ESP, chams, grenade prediction and warnings, event log |
| `CSGO SDK/Hooking` | Game hooks (CreateMove, FrameStageNotify, Present, move-message writer, ...) |
| `CSGO SDK/Menu` | Pastedora's menu and every control |
| `CSGO SDK/SDK` | Game classes, netvars, offsets |
| `docs/` | The port plan, the Pastedora vs csgo-legacy comparison, in-game test checklists |
| `scripts/` | `get-d3dx.ps1` |
| `CLAUDE.md` | Handoff for AI-assisted work: the agreed limits and how to work on this repo |

## Credits

- [Qualize/pastedora](https://github.com/Qualize/pastedora): the base. Its history is kept in this repo.
- [VeryElusive/csgo-legacy](https://github.com/VeryElusive/csgo-legacy): animation-fix and lag-compensation ideas.
- supremacy, Haskihook, Vader.tech, Mutiny and OneTap v1, all released by their own authors: references for the
  resolver, lag compensation and double tap.
- Jake: shared his FamilyHook research and Synergy source for study, which shaped the resolver's
  FamilyHook handling.
- FamilyHook's author: allowed his cheat to be studied; its anti-aim ideas are noted in `docs/RESEARCH.md`.
- [Pixel Operator](https://www.dafont.com/pixel-operator.font) by Jayvee Enaguas, CC0 1.0: the ESP's scaled pixel text.

## License

Pastedora was published without a license, so this repository doesn't carry one either: the original
code stays under its authors' rights, and changes here are shared on the same terms.
