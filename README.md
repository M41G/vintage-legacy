<p align="center">
  <img src="assets/vintage-banner.svg" alt="Vintage Legacy: community HvH client" width="820">
</p>

<p align="center">
  <b>A community hack-vs-hack client for the 2018 CS:GO legacy build.</b><br>
  Rebuilt from the ground up for accuracy, and limited to insecure HvH servers by design.
</p>

<p align="center">
  <img alt="Version 1.0.0" src="https://img.shields.io/badge/version-1.0.0-141821">
  <img alt="CS:GO 1.36.2.9" src="https://img.shields.io/badge/CS%3AGO-1.36.2.9%20(2018)-4C8DFF">
  <img alt="C++" src="https://img.shields.io/badge/C%2B%2B-latest-141821?logo=cplusplus&logoColor=white">
  <img alt="Windows x86" src="https://img.shields.io/badge/Windows-x86-4C8DFF?logo=windows&logoColor=white">
  <img alt="Visual Studio 2022" src="https://img.shields.io/badge/Visual%20Studio-2022-141821?logo=visualstudio&logoColor=white">
  <img alt="-insecure only" src="https://img.shields.io/badge/servers-%E2%80%91insecure%20only-4C8DFF">
</p>

<p align="center">
  <a href="#overview">Overview</a> ·
  <a href="#features">Features</a> ·
  <a href="#getting-started">Getting started</a> ·
  <a href="#usage">Usage</a> ·
  <a href="#files-and-logs">Files and logs</a> ·
  <a href="#scope">Scope</a> ·
  <a href="#project-layout">Project layout</a> ·
  <a href="#credits">Credits</a> ·
  <a href="#brand">Brand</a>
</p>

---

## Overview

Vintage is a ragebot, resolver, anti-aim and visuals suite for the March 2018 CS:GO client (patch
1.36.2.9, the LBY era before desync). It injects into the game and plays hack-vs-hack on community
servers where every player has agreed to play against cheats.

The 2018 legacy HvH scene is still active, but most of what circulates is a prebuilt download nobody
can read. Vintage is written to be understood line by line: it started from Pandora, and since then
nearly every system has been rewritten and tuned from real match logs.

## Features

### Aimbot and accuracy

| | |
| --- | --- |
| **Ragebot** | Multipoint with head and body scales, side points placed across your line of sight so they sit on the edges you can see, autowall, per-weapon groups (pistols, deagle/R8, rifles, AWP, scout, autos, SMGs, heavies, shotguns), knife and zeus bots. |
| **Hit chance** | Taken from the weapon's real spread cone over all 256 of the game's spread seeds, including landing and crouch inaccuracy. After auto stop brakes, the tick is predicted again, so hit chance uses the exact speed and spread the server will fire with. |
| **Autowall** | Wall exit search and damage loss as in the game's own code. Wall shots are checked again just before firing, and their damage is the worst of several rays across your spread cone, which matches what the server deals. |
| **Safe points** | A point is safe where the models they could be showing overlap: it still hits with the target turned to their LBY and to the yaw they sent, so it lands whether our guess, their LBY or their fake is real. Prefer or force them on a key. |
| **Auto stop** | Friction-aware braking with selectable modes. **Early** brakes before an enemy is shootable when they would be from where the brake leaves you, so you're already slow as they show, and only when the damage clears your minimum with room to spare. While a shot waits on hit chance it brakes to a full stop rather than hovering at accurate speed. **Between shots** only brakes once the gun will be ready by the time you're slow, so a scout or AWP bolt doesn't hold you still. Held off while auto peek returns after a shot. After an early brake it walks you on at accurate speed while they're still out of sight, so you come out already able to shoot instead of stopping short and braking a second time. |
| **Lethal handling** | When one shot kills: body aim, and a safe point over a bigger hit that isn't. |

### Resolver, animation and lag compensation

| | |
| --- | --- |
| **Resolver** | Reads each enemy's LBY exactly as the server sent it. Moving, standing, air and fake-walk modes; LBY flick prediction, last-move LBY, freestand, a brute force built around common LBY-breaker deltas that keeps the freestand side in rotation, and shot records. Fake-walkers are caught by how far they moved between updates, even at a 16-tick choke. A miss on any hitbox rules out the angles the bullet passed through, and hits teach each player's step. The freestand mode tries the open side right after its first miss, for players peeking with their real out. A player with no fake whose LBY has gone stale far from their eyes has their feet placed with their eyes, where the server has them. |
| **Animation fix** | Every choked tick simulated, choke counted from the alive-loop layer, exact speed recovered from the server's animation layers (slow and crouch walks included), duplicate packets skipped, anim-state fields verified against the game binary. |
| **Lag compensation** | Record validity that mirrors the server's own rules, with room left for your ping to wobble, and extrapolation for high-ping targets past the server's 200 ms history, on the ground or in the air. Players breaking lag compensation are timed: if their next packet reaches the server before your shot, the ragebot waits for the moment right after their next packet, when their newest record is exactly where the server checks; only when your ping leaves no such moment does it aim where their packets will put them (gravity, walls, ramps, bunny-hop landings and the curve of their air strafe included). **Prefer backtrack** shoots a record up to 100 ms back when it takes as much damage as the newest, to catch a peek before they pull back. |
| **Eye position** | Your shoot position follows the server's: the head-bone pull while landing or crouched, and no shot while it can't be matched. |

### Anti-aim and exploits

| | |
| --- | --- |
| **Anti-aim** | Per-condition settings (a Global set, with moving, air, crouching and fake-walking overrides), LBY breaker, manual directions, and freestanding that hides the real head behind penetration-checked cover, counts dormant enemies, turns into a nearby wall when nothing can reach the head and faces straight back in the open. The fake never sits within 90° of the real, and the standing real never within 35° of your LBY, measured against the flick you actually use (break logic's included). Whenever fake lag chokes nothing, the real is what gets sent. Distortion skips the yaws freestanding finds unsafe. **Never sideways** (on by default) keeps the real out of 45-135° off the nearest enemy, whatever picked it, since a sideways head is the easiest to hit. **Random breaker delta** (on by default) lands every LBY flick at a new delta, off the 90, 120 and 180 resolvers try first. |
| **Miss reaction** | Automatic, no setting: a per-enemy anti-brute. Every enemy shot near your head is confirmed (a miss once no damage from them follows within 0.3 s) and measured against where the server had you. The last six sides each enemy shot at (where a miss passed, where a hit found your head) are remembered; your head goes to the side furthest from them, picked at random among equal ones, within 30° of facing them or away, and held 8 s. Against that enemy the fake puts the head on the other side. Shots wide of where your head can be don't count. |
| **Fakelag** | Maximum, dynamic and break-LC modes. With double tap or hide shots on it chokes 1 tick at most (fake duck and fake-walk keep theirs): long chokes show as lag and use up the ticks the shift needs. The **on peek** trigger still chokes fully the moment an enemy is about to see you, while no double tap charge is held. |
| **Double tap** | Tickbase shift for a second shot on fast guns (logged 2-3 commands after the first on the AK and auto sniper; the follow-up asks a little less hit chance on its own), a teleport after the shot on slow ones and the knife (the slash or stab carries you at them), and **ideal tick**: the scout or AWP shot teleports you back to your auto peek spot. Turning it off mid-hop keeps a perfect bunny hop. A charged shot waits until the gun is ready on the server's clock, which runs behind ours while charged. |
| **Hide shots** | Your shot, the aimbot's or your own click (never on a packet's first command), is held back and goes out between two anti-aim ticks: the server animates only the first command of a packet and networks only the last, so neither is ever the shot. Enemies waiting to shoot your on-shot see your fake. No charge and no faster shooting; costs one tick when the shot would have been first. Double tap shots aren't hidden. Its own indicator pill, and an OK or SHOWN line per shot in the debug log. |
| **Fake duck** | Held key: everyone sees you fully crouched. The 2018 server lowers a shot toward the pose of the last packet, so when the ragebot can hit someone from standing height (checked with standing spread) you rise in a short packet sent once you're nearly up, shoot on the first standing commands of the next, and send it as soon as you're crouched again; the near-standing pose only shows between the two. Your view stays at standing height; double tap pauses while you use it. |
| **Air jump** | Spends the double tap charge so the server plays out the rest of your fall, lands you and jumps you again in one tick: to everyone else you bounce back up mid-air. With the key held, the recharge waits for the top of each jump, so you also hover at full height for about 0.2 s. |

### Visuals

| | |
| --- | --- |
| **ESP and chams** | Boxes fitted to the hitboxes, bold names, health and ammo bars, weapons and icons, flags in a pixel font; player, fake, LBY and backtrack chams in flat, material, shiny, metallic or crystal; glow styles; an on-shot skeleton; shot chams, a ghost of where the enemy was when you fired that fades over a few seconds; tracers in any colour; a bold damage number that rises and fades. Dormant players stay at their last spot in grey. Everything scales with resolution. The Players page has a live 3D preview: the game's own player model, read from its files, wearing your chams, glow and ESP; drag to turn it. |
| **Ground items** | Dropped weapons with the name centred over them and the magazine as a bar underneath (the round count while it isn't full), fading with distance and still shown while you're dead. The planted bomb carries its timer bar, and while it is being defused a second bar: green when the defuse finishes before the blast, red when it won't. |
| **World** | Fog (start, end, thickness, colour), sun shadow direction and distance, colour pickers for walls and props, and all of it can be kept per map with your global look as the fallback. |
| **Skins** | Knife model and a paint kit, wear, seed and StatTrak for every gun, saved apart from your configs. Every tile in the weapon grid shows the gun wearing its chosen skin. The editor opens over the whole menu: a large 3D model you can turn and zoom, the collection and grade, a CS:GO-style wear bar, a rarity filter and search over the skin grid, and chams for that weapon alone; all drawn from the game's own models, textures and paint kits. |
| **Indicators** | Rounded glass pills with an icon each, for double tap, hide shots, fake duck, LC, LBY (green while the server's LBY sits 35°+ off your real head) and its timing, manual direction, damage override, body aim and the bomb; they slide in, resize and change colour smoothly. A watermark pill with the VL mark, ping, frame rate and clock, and draggable keybind and spectator lists in the menu's card style. |
| **Bomb** | One pill from plant to blast: the site (from the planter's map location), a ring that fills while planting and drains with the fuse or the defuse, the damage it would deal you after armor, and a colour that runs green, yellow, orange, red as that damage nears your health. |
| **Menu** | A dark menu with grouped tabs, the page and its group in the header, condition tabs across the anti-aim page (a dot marks conditions with their own settings), settings on even rows with one scroll per page, one theme colour that tints every surface, your own logo, search, hotkey manager, config manager and scaling to 200%. |

### Grenades

| | |
| --- | --- |
| **Throw preview** | A glowing path that eases instead of jittering, bounces matched to the server's own rules, and a landing mark: the nade's icon in a ring with its name, flight time and the damage to the best target. Your own HEs and molotovs are then tracked through their real flight. |
| **Warnings** | Every enemy HE and molotov in flight: the same path and mark, with a ring draining as the fuse runs down, the seconds left, and what it would do to you; red when lethal, on a wide ring round the crosshair when off screen. Grenades in the air show their icon and name. |
| **Smoke** | Its cloud on the ground and a badge with a draining timer. |
| **Fire** | Drawn from the actual flames, out to where the burn damage really starts, as one solid fill with an outline that follows the ground, and a draining timer badge. |
| **HE field** | A soft fill fading from the blast, a glowing edge where it still hurts and a 50+ ring, each ray cut off where a wall stops it. |
| **Nade helper** | Saved lineups per map: stand spot, aim point, recorded route and landing. Hold a key and it walks you onto the spot on the game's own movement physics, aims, and runs, jumps and throws on the lineup's ticks. Throws are recorded from play, logged in full, and the OTC v3 community file can be imported. |

### Movement

Bunny hop and an air strafer that uses the optimal strafe angle (a standing jump with no keys goes
straight up), auto peek that walks you back onto the exact spot, air jump, edge jump,
fast stop, fake walk, accurate walk and slide walk.

### Diagnostics

Every shot can print *why* it hit or missed (spread, a wall, the resolver or backtrack), with timing
from calculation to server confirmation, how auto stop braked before it, and every wall it went
through with its thickness and cost. Hits you take print what your anti-aim was doing at the time,
and misses print what the enemy aimed at; both show the LBY the server holds beside the one we
predict. Double tap, nade throws and crashes write their own logs;
see [Files and logs](#files-and-logs).

## Getting started

### Requirements

- Windows, with the 2018 CS:GO client (patch 1.36.2.9) and Steam
- Visual Studio 2022 Build Tools: C++ desktop workload, v143 toolset, Windows 10 SDK
- A plain 32-bit `LoadLibrary` injector

### Build

```powershell
git clone https://github.com/M41G/vintage-legacy.git
cd vintage-legacy
powershell -ExecutionPolicy Bypass -File scripts\get-d3dx.ps1
& "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe" "CSGO SDK\CSGO SDK.vcxproj" /p:Configuration=stable /p:Platform=Win32 /m /v:m /nologo
```

`get-d3dx.ps1` downloads Microsoft's D3DX9 package from NuGet into `CSGO SDK\Libraries\d3dx`; it is
Microsoft-licensed, so it isn't committed. The build writes `CSGO SDK\stable\Vintage.dll`.

### Run

The easiest way is the launcher in `tools/launcher` (Rust; `cargo build --release`, then run
`target\i686-pc-windows-msvc\release\vintage-launcher.exe`). It finds the 1.36.2.9 client (the Legacy
folder, every Steam library, common folders, or browse) and refuses any other build, installs what's
missing (`d3dx9_43.dll`, and the ESP font if it was built with one), starts the game borderless at the
resolution you pick with `-insecure` (starting Steam first and waiting for it to sign in, if it isn't running) and injects `Vintage.dll`; with the game already running it
injects into it, but only if that game was started with `-insecure`. Both launchers add `-condebug`,
so `csgo\console.log` keeps the game's last messages if it ever closes on its own.

`scripts\play.ps1` does the same from PowerShell. Edit its paths and resolution at the top first.

```powershell
powershell -ExecutionPolicy Bypass -File scripts\play.ps1
```

To launch by hand instead, start the client windowed or borderless (exclusive fullscreen crashes this
build), then inject `Vintage.dll` at the main menu:

```powershell
& "path\to\Legacy\csgo.exe" -steam -insecure -windowed -noborder -novid -console -condebug
```

### Reload without restarting

Click the exit button at the bottom right of the menu to unload Vintage, rebuild, then inject into
the running game:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\play.ps1 -InjectOnly
```

## Usage

| Action | How |
| --- | --- |
| Open or close the menu | <kbd>Insert</kbd> |
| Load, save or create a config | **Configs** button at the bottom of the menu |
| Bind a feature | Its row's key box, then hold or toggle; the keyboard button at the top lists every bind |
| Find a setting | Search button at the top of the menu |
| Menu size, theme colour, blur, logo | Style tab |
| Custom logo | Put a PNG, JPG or BMP (176 × 72 fits best) in `vintage_logos\`, then **Refresh logos** |
| Skins | Visuals → **Skins** |
| Move the keybind or spectator list | Drag its header while the menu is open |
| Switch anti-aim condition | The tabs across the top of the Anti-aim page |
| Unload | Exit button at the bottom right of the menu |
| Shot debug log | Misc → **Resolver debug log** |

### Nade helper

1. Turn on **Misc → Nade helper** and hold a grenade: saved spots for it appear nearby.
2. Stand on one and look at its aim point, or bind **Auto throw** and hold the key to have it thrown.
3. To add lineups, turn on **Record throws** and throw normally; to fix one, stand on it, open the
   menu and use the editor, or send the throw report from `log.nades`.
4. To start from the community lineups, put the OTC v3 helper's `v3_helper.data` in the game folder
   and press **Import v3_helper.data**.

### Air jump

1. Turn on **Rage → Double tap** and **Misc → Air jump**, and bind both. Hold a gun.
2. Jump and hold the air jump key. Near the ground it fires on its own; it can't fire high up, since
   a jump only ever starts from the ground.
3. Keep holding to chain: you rise, hover at the top while the charge refills, drop and bounce again.

## Files and logs

All in the game folder, next to `csgo.exe`.

| File | Contents |
| --- | --- |
| `default.cfg`, `hvh.cfg`, ... | Menu configs |
| `vintage_active.txt` | The config that was loaded last; it loads again on the next inject |
| `vintage_skins.txt` | Skin choices for every weapon |
| `vintage_maps.txt` | World looks kept per map |
| `vintage_keybinds.txt`, `vintage_spectators.txt` | Where the keybind and spectator lists were dragged |
| `vintage_logos\` | Your logo images |
| `vintage_fonts\smallest_pixel-7.ttf` | Optional: the Smallest Pixel-7 ESP font (freeware for personal use, so not shipped) |
| `launcher.ini` | The launcher's remembered paths and resolution (next to the launcher) |
| `vintage\nades\<map>.json` | Nade helper lineups, one file per map |
| `v3_helper.data` | Optional: the OTC v3 community lineups to import |
| `log.resolver` | Per-shot reports (with **Resolver debug log** on) |
| `log.antiaim` | Hits you took and enemy misses, with what your anti-aim showed (with **Resolver debug log** on) |
| `log.doubletap` | Double tap charge, shift and server-answer trace |
| `log.nades` | Every hand-thrown grenade: stand, jump and release spots, exact aim, timing, landing, and the lineup as JSON |
| `log.crash` | Faults in Vintage's code with the offsets of its functions on the stack; read against `CSGO SDK\stable\Vintage.map.live` |
| `csgo\console.log` | The game console (with `-condebug`, which both launchers add) |

## Scope

Vintage only works on the 2018 client and only on servers started with `-insecure`. That is
deliberate:

- It is pinned to patch 1.36.2.9; its offsets and signatures target that build only.
- It unloads itself if the game wasn't launched with `-insecure`.
- It contains **no anti-cheat evasion**: no VAC bypass, hidden threads, syscalls, manual mapping,
  `sv_pure` bypass or string obfuscation. Code like that was stripped from the base on day one.

The netcode tricks HvH is known for (double tap, hide shots, fake duck, anti-aim, fakelag) only
change how your own client reports itself to the server: its tickbase, choke, pose and angles. They
affect nobody else's machine. Vintage has **nothing that targets other players or the server host**:
no P2P or client-crash exploits, no remote code execution, no denial of service. It is a client for
consensual HvH, not a tool for attacking people.

## Project layout

| Path | Contents |
| --- | --- |
| `CSGO SDK/Features/Rage` | Ragebot, resolver, animation fix, lag compensation, anti-aim, fakelag, double tap |
| `CSGO SDK/Features/Visuals` | ESP, chams, indicators, grenade prediction and warnings, nade helper, event log |
| `CSGO SDK/Features/Miscellaneous` | Movement (strafer, auto peek, auto stop), skins, buy bot |
| `CSGO SDK/Hooking` | Game hooks: CreateMove, FrameStageNotify, Present, the move-message writer and more |
| `CSGO SDK/Vintage` | The menu: the Vintage menu framework on Dear ImGui; every option is declared in `defs.cpp`. Also the readers and software renderer behind the 3D weapon and player previews |
| `CSGO SDK/SDK` | Game classes, netvars and offsets |
| `CSGO SDK/Utils` | Crash handler, input, logging, threading |
| `docs/` | Port plan, Pandora vs csgo-legacy comparison, research notes, in-game test checklists |
| `scripts/` | `get-d3dx.ps1`, `play.ps1`, and the website's generators: `site-menu.py` (menu preview) and `site-changelog.py` (changelog) |
| `index.html`, `site/` | The website: features, an interactive menu preview and a changelog built from the commit history |
| `tools/launcher` | The Rust launcher |
| `CLAUDE.md`, `AGENTS.md` | Handoffs for AI-assisted work: the agreed limits and how to work on this repo |

Pure math (resolver, lag compensation, anti-aim, strafing and walking, safe points, air jump, blast
damage, lineups) lives in small headers that are self-tested on their own.

## Credits

> **Under review.** These credits are being corrected: some sources are missing or described wrongly. The list below
> stands until the corrected one replaces it.

- Pandora by Michal, published as [Qualize/pastedora](https://github.com/Qualize/pastedora): the base. Its history is kept in this repository.
- [VeryElusive/csgo-legacy](https://github.com/VeryElusive/csgo-legacy): animation-fix and lag-compensation ideas.
- [VeryElusive/game-hack](https://github.com/VeryElusive/game-hack) (2023 CS:GO, concepts re-checked for 2018): the
  real-command shift behind air jump.
- [emilyinure/solace-csgo](https://github.com/emilyinure/solace-csgo): safe points, view-relative multipoints,
  miss elimination on every hitbox, and the move-layer speed formula.
- Fatality 2018 by philip015, with DucaRii (Lua/scripting) and Jewls (visuals), released by philip015 as CC0
  ([source of an older version](https://github.com/UnsereKleineHacker/fatality2018)): ideas for the freestanding
  peek sweep, sticky target selection, the automatic body-aim rules, dormant ESP that follows sound, fake duck's
  packet layout and the dropped weapon and bomb ESP. Studied
  as source only and rewritten here; none of its code is included.
- supremacy, Haskihook, Vader.tech, Mutiny and OneTap v1, all released by their own authors: references for
  the resolver, lag compensation and double tap; Vader.tech's flying-grenade badges inspired ours.
- Jake: shared his FamilyHook research and Synergy source for study, which shaped the resolver's FamilyHook handling.
- FamilyHook's author: allowed the cheat to be studied; its anti-aim ideas are noted in `docs/RESEARCH.md`.
- [Nekiplay/GrenadeHelper](https://github.com/Nekiplay/GrenadeHelper) and the OTC v3 helper data by
  Neki_play and v1pix: the lineup format the importer reads. The data itself is not included.
- Mikecool's primordial indicator script: the style of the indicator panels.
- [Pixel Operator](https://www.dafont.com/pixel-operator.font) by Jayvee Enaguas, CC0 1.0: the ESP's scaled pixel text.

## Brand

The mark is a white V with the L running out in the accent blue. Assets live in `assets/`:
`vintage-banner.svg` (this page's header), `vintage-logo.svg` (mark and wordmark, for dark
backgrounds) and `vintage-icon.svg` (app icon). The menu uses the same palette.

| | Name | Hex | Use |
| --- | --- | --- | --- |
| <img src="https://img.shields.io/badge/-%20%20%20%20-0B0D12" alt=""> | Night | `#0B0D12` | Background, base |
| <img src="https://img.shields.io/badge/-%20%20%20%20-141821" alt=""> | Slate | `#141821` | Panels, surfaces |
| <img src="https://img.shields.io/badge/-%20%20%20%20-2A3342" alt=""> | Steel | `#2A3342` | Borders, dividers |
| <img src="https://img.shields.io/badge/-%20%20%20%20-4C8DFF" alt=""> | Accent | `#4C8DFF` | Primary, active |
| <img src="https://img.shields.io/badge/-%20%20%20%20-F2F4F8" alt=""> | Cloud | `#F2F4F8` | Text, highlights |

## License

Pandora was published without a license, so this repository doesn't carry one either: the original
code stays under its authors' rights, and changes here are shared on the same terms.
