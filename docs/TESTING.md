# In-game test: Pastedora steps 1-5

Client: the 2018 legacy build (1.36.2.9). DLL: `CSGO SDK\stable\Vintage.dll`.
Injector: the existing plain LoadLibrary one, `build_x86\Release\inject.exe` (injects a `.live` copy so rebuilds still work).

```powershell
& "path\to\inject.exe" "CSGO SDK\stable\Vintage.dll"
```

Menu: **Insert**. Crash log: `log.ams` in the game folder (exception address + last hook id).

## 1. Guard
- [ ] Launch **without** `-insecure`, inject: "Launch CS:GO with -insecure." box, cheat does nothing, game keeps running.
- [ ] Launch **with** `-insecure`, inject: menu opens on Insert.

## 1b. Vintage menu (phase 1) - retired, back on the old menu
- [ ] Panel is open right after inject; Insert hides and shows it.
- [ ] Clicking the panel doesn't shoot or turn the view; typing a config name doesn't move you.
- [ ] Toggles work in game: Visuals > Player ESP + Box draws boxes, Remove scope removes the lens.
- [ ] Alt-tab / change resolution: panel survives (device reset).
- [ ] Saved configs land as `.cfg` files in the game folder.

## 1c. Full menu (phase 2) - retired, back on the old menu
- [ ] All 7 tabs open; Weapons scrolls through all 10 groups.
- [ ] Colours: change Box colour, ESP box follows (also with an animated colour mode).
- [ ] Multi-selects: Removals > Smoke removes smoke; Flags > Money shows money.
- [ ] Keybinds: right-click "Third person active", bind a key (toggle), it switches third person.
- [ ] Hotkey list (keybinds button) scrolls with 8+ binds.
- [ ] Manual AA: bind keys to Direction values, the manual arrows follow.
- [ ] Rage fires with "Aimbot active" on and nothing bound.
- [ ] Save a config, change things, load it: everything incl. weapon groups and hotkeys comes back.
- [ ] Keybinds fire with the panel closed; typing them in chat/console does nothing.
- [ ] Search: "color", "box col", "rifles hit" each find the right control near the top.

## 1d. Fake ghost chams
- [ ] Anti-aim on, Fake yaw Static, third person, Players > Fake ghost on: a second model faces your fake.
- [ ] Ghost shows = LBY: the ghost turns to your LBY and snaps on each flick.
- [ ] No ghost while frozen (freeze time) or when the angles line up.

## 1e. Freestanding
Needs a bot or player that has a gun (bot_stop 1 is fine). Anti-aim on, Freestanding on, Fake yaw = Freestand (exposed), third person + Fake ghost on.
- [ ] Stand beside a thick wall or box with the enemy across: the real head turns behind it.
- [ ] Thin wood/doors don't count as cover; concrete does.
- [ ] The fake ghost points the other way, into the open.
- [ ] Walk around the cover: the real yaw follows without flickering.
- [ ] No FPS drop with 5 enemies on screen.

## 1f. Double tap, stage 1 (Anti-aim tab > Exploits: Double tap on, bind the key)
Offline listen server first. Console `sv_maxusrcmdprocessticks` should say 16.
- [ ] Movement and shooting still work normally with double tap OFF (the move-message hook moved to slot 23).
- [ ] Double tap ON, stand still ~1 s: the game doesn't stutter or rubber-band while charging.
- [ ] Run forward and shoot: right after the shot you snap forward a few steps (the server ran ~14 extra ticks).
- [ ] Toggle F off while charged: one small snap, then normal.
- [ ] Expected for now: the second shot does NOT come faster yet (stage 2), and you may see a brief prediction jitter after each shift.

## 1g. Fake-walk, grenade warnings, resolver log
- [ ] Fake-walk (bind the key, speed ≤ 14): no stutter or snap-back. Double tap pauses itself while fake-walking.
- [ ] A bot's HE / molotov near you: orange path, ring at the landing spot, "HE 1.2s -57" (red "LETHAL" if it kills) or "FIRE 0.8s"; off screen it sits around the crosshair pointing at it.
- [ ] Your own HE thrown at your feet also warns.
- [ ] Misc > Resolver debug log on: every shot prints a `[resolver]` line in the console and appends to `log.resolver` in the game folder.

## 1h. Double tap, stage 2 (F on, rifle or pistol; Resolver debug log on)
- [ ] Charge 1 s, hold fire on a bot: two shots land back to back (next tick), not one round trip later.
- [ ] Console shows `[doubletap] server tickbase X, expected Y (off by 0)` after each shift. Send me any non-zero "off by".
- [ ] AWP / scout / deagle / autos / shotguns: no double tap (fire delay longer than the 14-tick shift).

## 1i. Accuracy, grenades, DT indicator (2026-12-14)
- [ ] Indicators: "DT" bottom-left (green charged, yellow "DT n" charging, red empty). Keybind list shows "Double tap".
- [ ] Grenades: throw an HE / molotov (or a bot's) without holding a grenade: white path + ring + timer; orange/red with damage when it can reach you.
- [ ] Shots: each `[resolver]` line now ends `you: speed S/A hc H cone C off O deg`. Send spread misses: off <= cone = real spread; off far past cone = aim never applied.

## 2. Offline with bots (`map de_mirage`, `bot_add`)
Bots skip the resolver, so this checks animfix and lag comp only.
- [ ] No crash on inject, round restart, map change, bots going dormant and back.
- [ ] Bot models look normal: no feet sliding or jitter while running, stopping, crouching, jumping, landing.
- [ ] Backtrack chams stay on the bot's real path and vanish past ~200 ms (dead time + window).
- [ ] Remove scope on, scope in with AWP: lens overlay gone (fixed signature).

## 3. HvH server (real players)
- [ ] Resolver mode text on ESP changes sensibly: `moving` while running, `flick` / `distortion` on LBY updates, `last move` / `freestand` / `bruteforce` standing.
- [ ] Fakewalkers read as standing, not `moving`.
- [ ] Manual override key now picks the **enemy** in your crosshair.
- [ ] Hit rate vs before; note misses "due to resolver" vs "spread".

## Report back
- Crash: the `log.ams` line.
- Anything that looks off: which check, what you saw.
- Latency question (step 5): does backtrack miss more with fake ping on or off?
