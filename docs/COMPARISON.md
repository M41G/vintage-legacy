# Pandora vs csgo-legacy: animfix, resolver, lag comp

A snapshot from 2026-12-13, before Vintage's own work: Pandora, the base, next to
[VeryElusive/csgo-legacy](https://github.com/VeryElusive/csgo-legacy) (`base/`), which is not part of this repo.
"Pandora" below means the code as it was then, not Vintage today.

## Verdict

| Area | Better | Why |
|---|---|---|
| Resolver logic | Pandora | Full LBY-era resolver: walk / stand / air, last-move LBY, 0.22s + 1.1s flick prediction, freestand, brute on misses, manual override. csgo-legacy's resolver is only an LBY-update check plus a Lua callback. |
| Choked-tick count | csgo-legacy | Counts commands from layer 11 (alive loop) cycle advance. Pandora uses the simtime delta, which is wrong when simtime doesn't move or tickbase shifts. |
| Duplicate packets | csgo-legacy | Skips updates where layer 11 cycle + playback rate are unchanged (no new server data). Pandora re-animates them. |
| Velocity fix | csgo-legacy | Layer 6 playback rate 0 = truly standing (zero velocity). Layer 11 weight gives exact speed as a portion of max speed. Clamps velocity to `m_flMaxSpeed` by adding choked ticks. Pandora guesses fakewalk/fakeflick from thresholds. |
| Anim state restore | csgo-legacy | Restores the full anim state from the previous record, then feet cycle, move weight, strafe sequence/weight/cycle, acceleration weight from layers 6/7/12. Interpolates duck amount and velocity across choked commands. Pandora restores feet cycle + feet yaw rate and one raw offset (`+0x180`). |
| Choked-tick simulation | csgo-legacy | Pandora builds `m_vecSimulationData` with a single entry, so its "per-tick" loop runs once. |
| Multi-matrix | csgo-legacy | Animates 3 sides (resolved, abs yaw +120, -120) and keeps a bone matrix for each, for safe points. Needs ragebot changes to use. |
| Record validity | csgo-legacy | `Validity()` checks the `sv_maxunlag` dead time and the 0.2s window. Pandora's check had bugs, since fixed. |
| Local LBY timer | Tie | Both rebuild the 0.22s / 1.1s realign timer. |

## What came of it

The six bugs this comparison found in Pandora were fixed on 2026-12-13 (landing time, manual override picking teammates,
an unclamped latency, an inverted bounds check, ticks added to seconds, a duplicated block). Then, from csgo-legacy:

| Part | State |
|---|---|
| Choked commands counted from layer 11, duplicate packets skipped | Ported (`CountChokedTicks` in `AnimationSystem.cpp`) |
| Velocity fix | Ported (`RefineVelocity`) |
| Anim state restore, duck and velocity per command | Partly ported, at offsets checked for this client: only the fields the layers drive are restored |
| Record validity with the `sv_maxunlag` dead time | Ported, later rewritten to the server's exact rules (`LagCompMath.hpp`) |
| Three-sided matrices for safe points | Not ported. Safe points use the overlap of the real, LBY and sent yaws instead (`SafePointMath.hpp`) |

Pandora's resolver modes were kept and have been reworked since; see [PLAN.md](PLAN.md).

## Client check (1.36.2.9, Mar 07 2018)

- 129 of 142 Pandora signatures hit exactly once in the client binaries.
- Misses that don't matter: 5 are commented out; `SetNextThink` and the `CMDL` helpers (4) are never called; `SetLocalPlayerReady` is null-checked.
- Duplicate hits: `m_StdStringAssign` (engine) hits two identical copies, either works. `m_uServerGlobals` (server.dll, local server only) hits 7 times.
- Fixed: scope lens return address hit the wrong function first; signature extended to `FF 50 3C 8B 4C 24 20 8B 54 24 1C` (unique).
- Anim state (from `SetUpLean` disassembly): last velocity test time `0x158`, velocity last `0x15C`, target acceleration `0x168`, acceleration `0x174`, **acceleration weight `0x180`** (Pandora's write is correct). Strafe fields (from `SetUpMovement` and `Reset` disassembly): change weight `0x190`, cycle `0x198`, sequence `0x19C` (int, reset to -1), changing flag `0x1A0` (byte), duration `0x1A4`.

## Caveat

Layer indices, anim state field offsets (`+0x180`, `flMoveWeight`, `flStrafeWeight`...) and signatures must match the exact 2018 client. csgo-legacy targets its own legacy build; check each offset against the 1.36.2.9 client before relying on it.
