# Pastedora vs csgo-legacy: animfix, resolver, lag comp

Base: `CSGO SDK`. Reference: [VeryElusive/csgo-legacy](https://github.com/VeryElusive/csgo-legacy) (`base/`), cloned separately, not part of this repo.

## Verdict

| Area | Better | Why |
|---|---|---|
| Resolver logic | Pastedora | Full LBY-era resolver: walk / stand / air, last-move LBY, 0.22s + 1.1s flick prediction, freestand, brute on misses, manual override. csgo-legacy's resolver is only an LBY-update check plus a Lua callback. |
| Choked-tick count | csgo-legacy | Counts commands from layer 11 (alive loop) cycle advance. Pastedora uses the simtime delta, which is wrong when simtime doesn't move or tickbase shifts. |
| Duplicate packets | csgo-legacy | Skips updates where layer 11 cycle + playback rate are unchanged (no new server data). Pastedora re-animates them. |
| Velocity fix | csgo-legacy | Layer 6 playback rate 0 = truly standing (zero velocity). Layer 11 weight gives exact speed as a portion of max speed. Clamps velocity to `m_flMaxSpeed` by adding choked ticks. Pastedora guesses fakewalk/fakeflick from thresholds. |
| Anim state restore | csgo-legacy | Restores the full anim state from the previous record, then feet cycle, move weight, strafe sequence/weight/cycle, acceleration weight from layers 6/7/12. Interpolates duck amount and velocity across choked commands. Pastedora restores feet cycle + feet yaw rate and one raw offset (`+0x180`). |
| Choked-tick simulation | csgo-legacy | Pastedora builds `m_vecSimulationData` with a single entry, so its "per-tick" loop runs once. |
| Multi-matrix | csgo-legacy | Animates 3 sides (resolved, abs yaw +120, -120) and keeps a bone matrix for each, for safe points. Needs ragebot changes to use. |
| Record validity | csgo-legacy | `Validity()` checks the `sv_maxunlag` dead time and the 0.2s window. Pastedora's check has bugs (below). |
| Local LBY timer | Tie | Both rebuild the 0.22s / 1.1s realign timer. |

## Bugs found in Pastedora (all fixed 2026-12-13; bounds check renamed `IsRecordInBounds`)

1. `AnimationSystem.cpp:450`: the landing time is `simtime - playbackRate / cycle`. Time elapsed in a layer is `cycle / playbackRate`. The comment above it argues for the wrong one.
2. `Resolver.cpp:540`: the manual override target loop skips enemies (`!entity->IsTeammate(local)` then `continue`), so it only ever collects teammates and override never fires on enemies.
3. `LagCompensation.cpp:140`: `std::clamp(correct, 0.f, 1.f);` discards its result, so nothing is clamped. It also ignores `sv_maxunlag` and its own `bDeadTimeCheck` / `tickbase_shift` parameters.
4. `LagCompensation.cpp:120`: `IsRecordOutOfBounds` returns true when the record is *in* bounds, and true (valid) when there is no net channel.
5. `Resolver.cpp:439`: the next LBY update time adds `TIME_TO_TICKS(...)` (ticks) to `m_flAnimationTime` (seconds).
6. `AnimationSystem.cpp:581-604`: duplicated `if (previous.IsValid())` block; the `else` is unreachable.

## Port plan (in order)

1. Fix Pastedora bugs 1-6. Small, certain wins.
2. ~~Port choked-command count from layer 11 (`record_utils.inl:70-99`) and the duplicate-packet skip (`animations.cpp:62-68`).~~ Done 2026-12-13 (`CountChokedTicks` in `AnimationSystem.cpp`).
3. ~~Port the velocity fix (`record_utils.inl:101-181`) and replace the fakewalk thresholds with it.~~ Done 2026-12-13 (`RefineVelocity`). Fakeflick check kept for now; drop it if in-game testing shows it misfires.
4. ~~Port the anim state restore and per-command duck/velocity interpolation (`animations.cpp:283-409`).~~ Done 2026-12-13: move weight condition, duck lerp, stand-velocity guard, strafe weight/cycle/sequence (layer 7) and acceleration weight (layer 12) at verified offsets. Full anim state restore skipped: only needed for 3-side matrices (step 6).
5. ~~Port record validity with the `sv_maxunlag` dead time (`record_utils.inl:191-229`).~~ Done 2026-12-13: dead time came with bug fix 3; lerp now rounded to ticks like the server. Not ported: csgo-legacy's tick-slack count (nothing uses it until doubletap needs it) and its out-only latency (Pastedora adds incoming too; settle in game).
6. Later: 3-side matrices + safe points in the ragebot.

Keep Pastedora's resolver modes; feed them the better data from steps 2-4.

## Client check (1.36.2.9, Mar 07 2018)

- 129 of 142 Pastedora signatures hit exactly once in the client binaries.
- Misses that don't matter: 5 are commented out; `SetNextThink` and the `CMDL` helpers (4) are never called; `SetLocalPlayerReady` is null-checked.
- Duplicate hits: `m_StdStringAssign` (engine) hits two identical copies, either works. `m_uServerGlobals` (server.dll, local server only) hits 7 times.
- Fixed: scope lens return address hit the wrong function first; signature extended to `FF 50 3C 8B 4C 24 20 8B 54 24 1C` (unique).
- Anim state (from `SetUpLean` disassembly): last velocity test time `0x158`, velocity last `0x15C`, target acceleration `0x168`, acceleration `0x174`, **acceleration weight `0x180`** (Pastedora's write is correct). Strafe fields (from `SetUpMovement` and `Reset` disassembly): change weight `0x190`, cycle `0x198`, sequence `0x19C` (int, reset to -1), changing flag `0x1A0` (byte), duration `0x1A4`. `0x194` (target weight) inferred from the leaked layout.

## Caveat

Layer indices, anim state field offsets (`+0x180`, `flMoveWeight`, `flStrafeWeight`...) and signatures must match the exact 2018 client. csgo-legacy targets its own legacy build; check each offset against the downloaded client before relying on it.
