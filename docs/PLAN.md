# Vintage: port plan from the 2018 sources

Sources surveyed (author-released, read in full where it mattered): Panguins OneTap (2017, onetap v1),
Vader.tech, Mutiny, Haskihook, supremacy-reborn. All cloned to the scratchpad; nothing copied yet.
Evasion code in them (syscall.h, xorstr, VMProtect, injectors, engine patches) is excluded everywhere.

Effort: S = under an hour, M = a few hours, L = a day or more. Every phase ends with a build and an
in-game test from TESTING.md before the next one starts.

---

## Phase 0: bugs in our own code (all S, all confirmed by reading our source)

Done 2026-12-14: 0.1-0.8 fixed, both configs build; untested in game. 0.9 lands with 2.4.

| # | Where | Bug | Fix |
|---|---|---|---|
| 0.1 | `Ragebot.cpp:1814-1817` `GetBestLagRecord` | `if (it->m_bTeleportDistance) continue;` runs *after* the record was added, so records from before a teleport are kept. The server never backtracks past one. | `break` instead, and add the record only before it. |
| 0.2 | `Resolver.cpp:378` `PredictBodyUpdates` | Checks **our** ground flag, so LBY flick prediction switches off whenever we are in the air; our death also wipes the enemy's move data. | Use the target's flags; don't touch their data on our death. |
| 0.3 | `CreateMove.cpp:202, 215` local animation | `if (FL_ONGROUND)` tests a constant, so the anim state is always "on ground" and the landing branch never runs; our LBY timing after landing is wrong. Land time also divides `rate / cycle`. | Test `local->m_fFlags() & FL_ONGROUND`; `cycle / rate`. |
| 0.4 | `FakeLag.cpp:499, 549` | `curtime + 0.3 == m_flBodyPred` (exact float equality) is never true: the "LBY update" fakelag trigger never fires. | `0 < m_flBodyPred - curtime && m_flBodyPred - curtime <= 0.3f`. |
| 0.5 | `SendNetMsg.cpp:147-151` `ProcessPacket` | `it = erase(it)` then `++it`: skips entries, undefined behaviour (crash risk) when erase returns `end()`. | Standard erase loop. |
| 0.6 | `Resolver.cpp:512` `ResolveManual` | Ignores `bDisallow`, so manual override also overrides flick/resolved records; its statics are shared by every player. | Honour `bDisallow`; per-player state. |
| 0.7 | `Resolver.cpp` move data | `m_bCollectedValidMoveData` never cleared on round start, respawn, or when the 128-unit check fails: stale last-move LBY gets used. | Clear on those events; recompute the distance check every call. |
| 0.8 | `Resolver.cpp` `GetChokedPackets` | Raw simtime delta + a static array never reset. | Use `record->m_iChokeTicks` (the layer-11 counter we already have). |
| 0.9 | `ShotInformation.cpp:269-293` | Both hit branches are empty: hits teach the resolver nothing. | Filled in by 2.4. |

---

## Phase 1: double tap stages 2 and 3

**On hold (user, 2026-12-14):** resolver work first. Code stays in; nothing further until resumed.

Done 2026-12-14: 1.1-1.4 built (tickbase pin after the shift, forced send, `[doubletap]` OK/FAILED line); tickbase hooks use the `m_nTickBase` netvar. Since then: weapon check by type (cycle-time offset unverified), slow guns teleport instead (TP), recharge 0.2 s and no fakelag wait, DT/TP indicator + keybind list. Per the onetap author's server code, double-tap fakes now get a far-future tick_count so the server counts them for the shift but doesn't run them. 1.5 sliders skipped. Never confirmed in game: no `[doubletap] OK` line seen yet.

Haskihook's real double tap turned out cruder than our stage 1 (no recharge, relies on held attack in the
extra commands); its recipe still maps well onto ours. Our `RunCommand` already skips far-future
(recharge) commands, so the client and server stay in step while charging.

| # | What | Effort |
|---|---|---|
| 1.1 | Store the shot's tickbase in `DoubleTap_t`; after the clamp in `WriteUsercmdDeltaToBuffer`, push one `g_iTickbaseShifts` entry `{newestCommand + 1, shotTickbase + 1 + shift}`. `OnPredictionUpdate` / `OnRunSimulation` (already wired) apply it, so `CanShoot()` (which reads `m_nTickBase`) sees the jump and the ragebot fires shot two on the next tick. | S |
| 1.2 | Force `*bSendPacket = true` on a charged shot, so other choked commands don't cut the shift short. | S |
| 1.3 | Only double tap when the weapon's fire interval fits in the shift (rules out AWP, SSG, R8, shotguns, zeus, and auto-snipers at 14 ticks). | S |
| 1.4 | Verify with a log: networked vs predicted tickbase in `FRAME_NET_UPDATE_END`; off by exactly the shift = 1.1 is wrong. | S |
| 1.5 | Menu: shift amount and recharge delay sliders. | S |

---

## Phase 2: resolver

Done: 2.1 (cap at 2 flick misses, not 3, given ~190 ms ping), 2.2 + 2.3 (one standing brute rotation: away+180, current LBY, LBY+110/-110/+180, last-move +-35, away; repeats within 35 deg dropped; `ResolverMath.hpp`, self-tested), 2.5 (leg-shot misses don't advance guesses; backtracked shots still count since validity is now exact), 2.6 (air: velocity +180 / -90 / +90, LBY last; misses kept across jumps), 2.4 + 0.9 (learn from hits: a head hit or a hit on the aimed group stores that mode's guess step per player, kept across rounds; hit log shows the winning guess vs LBY / sent yaw / movement), 2.7 (shot records: a shot on the newest command sent means the networked angles are the aim; resolve to them, mark resolved, prefer head), 2.8 (fake-walk mode: direction from origin change, +180 / -90 / +90 / forward per miss; no flick shots on fake-walkers). Also: LBY-breaker detection via layer 3 activity 979; walk alternates LBY and sent yaw on misses. Shot log now carries per-mode session hit totals, pitch, sent yaw vs our guess. Data so far from real players: runner misses with dead-on aim and exact records; standing flick misses on likely LBY breakers.

| # | Idea (source) | What changes in ours | Effort |
|---|---|---|---|
| 2.1 | **LBY flick miss cap** (supremacy) | `PredictBodyUpdates` keeps shooting a predicted flick forever; stop after 3 flick misses (`m_iMissedShotsLBY`, counted but never read). | S |
| 2.2 | **Stand brute without move data** (supremacy STAND2) | BRUTE 2 tries away+180 / away±145 only; cycle away+180, LBY, LBY+180, LBY±110, away. Those LBY offsets are the common breaker deltas. | S |
| 2.3 | **Current LBY as a brute step** (OneTap) | Try the current LBY after last-move, skipped when within 35° of it. | S |
| 2.4 | **Learn from hits** (OneTap) | On a head hit on a non-backtracked shot, remember the resolver mode/angle that hit and use it first for that player; clear it on a miss with that mode and on round start. Feeds `m_bResolved` so prefer-body logic uses it. | S-M |
| 2.5 | **Only count real resolver misses** (OneTap) | Leg-aimed and backtracked shots don't advance the brute (except on known flick records). | S |
| 2.6 | **Air resolver** (supremacy) | `ResolveAir` always uses LBY, which is stale in the air; use velocity yaw, then +180 / -90 / +90 per miss (`m_iMissedShotsAir`, never read). | S |
| 2.7 | **Shot records** (Vader, supremacy `MatchShot`) | We compute `m_bIsShoting` but never use it: aim the shot record first when choke ≤ 2 (real angles), fix pitch from the previous record when more. | S |
| 2.8 | **Fakewalk resolver** (Mutiny) | Fakewalkers go to the stand resolver now; try start-of-move direction +180, velocity +180, then the forward versions. | S |
| 2.9 | **LBY pattern resolver** (Mutiny) | Record LBY-to-eye and LBY-to-previous-LBY at each update; when a delta repeats within 10-15°, label static-relative-to-eye or spin and predict from it. Slots in before the brute. | M |
| 2.10 | Later: **real yaw from blood** (Mutiny) | On a hit, rewind and sweep yaw until the reported hitgroup matches the server's blood point. Strongest data, about 270 bone setups per hit. | L |

---

## Phase 3: lag compensation

Done (not in the original plan, forced by ~190 ms ping): tick_count rounded the way the server does; record validity copies the server's rules (`LagCompMath.hpp`, self-tested); newest record extrapolated along velocity when every record is past the 200 ms history cutoff (ground only, gap <= 100 ms). 3.1-3.3 below still open.

| # | Idea (source) | What changes | Effort |
|---|---|---|---|
| 3.1 | **Shoot LC breakers when it's safe** (supremacy, Vader) | `GetBestLagRecord` refuses any teleporting player today. If their remaining choke still covers our latency, the newest record is valid on arrival: shoot it. | S |
| 3.2 | **Scan two records** (Vader) | Scan the best record and the oldest valid one; keep the higher damage. (Not Vader's `tick_count % 5` throttle.) | S |
| 3.3 | **Extrapolate LC breakers** (Mutiny, supremacy, Vader) | Predict them forward in whole choke steps (the server only moves them per packet): gravity, slide, ground check, then shift the bone matrix. `Movement.cpp` already has `SimulateMovement` / `ExtrapolatePlayer`, unused. Limit to steady movement or raise hit chance for it. | L |

---

## Phase 4: anti-aim and movement

| # | Idea (source) | What changes | Effort |
|---|---|---|---|
| 4.1 | Local LBY timing | Comes free with 0.3 (correct landing detection). | - |
| 4.2 | **Fakewalk stop timing** (supremacy). Choke cap at 14 already fixed 2026-12-14. | Simulate `sv_friction` / `sv_stopspeed` to stop exactly on the sent tick, instead of a fixed 25% of the choke. | S |
| 4.3 | **Freestanding for standing enemies** (OneTap) | Our new freestanding only predicts peeks from enemy velocity; also shift a still enemy's eye 20-140 units sideways and require two agreeing samples. More autowall calls. | M |
| 4.4 | **Edge anti-aim** (Vader) | Find the nearest wall with a 20-step trace circle and put the head into it. Pairs with freestanding in tight spots. | S |
| 4.5 | Pre-flick (Vader, supremacy) | Extra rotation the tick before the LBY update. Only matters against animation-layer-3 flick detection. Optional. | S |
| 4.6 | Fake duck (ours, after phase 1) | Choke 14, crouch only on the last ticks. No source has one for this era. | M |

Skipped: Vader's fake flick (its own author called the tickbase part unfinished).

---

## Phase 5: enemy grenade prediction (where it lands, when it goes off)

Done 2026-12-14 (ahead of order): HE + molotov from enemies, self, and teammates with friendly fire; path, ring, timer, HE damage, off-screen label. Trace-filter bugs fixed. Untested in game; `m_vecVelocity` updating in flight unconfirmed.

None of the five sources simulates other players' grenades; ours is the best base. `GrenadePrediction.cpp`
already has the full physics (bounce, slide, detonation timing) and the HE damage-with-armor curve.

- **Generalise `Simulate`** to start from any position, velocity, grenade type and elapsed ticks; the local
  throw becomes a caller of it.
- **For every in-flight enemy grenade** (`CBaseCSGrenadeProjectile`, `CMolotovProjectile`, `CSmokeGrenadeProjectile`):
  start from the networked origin + `m_vecVelocity`, simulate, cache until its simulation time changes.
  - Checked in your `client.dll`: `DT_BaseGrenade`, `m_vecVelocity`, `m_hThrower`, `m_DmgRadius` and
    `CMolotovProjectile` exist. `m_nExplodeEffectTickBegin` does **not** exist in this build, so "already went
    off" has to come from the entity disappearing (HE / flash) or stopping (smoke).
  - No spawn time is networked: track the tick each grenade was first seen to estimate the fuse.
- **Draw:** predicted path, a ring at the landing point (`m_DmgRadius`, or the molotov radius), a countdown,
  for HE the damage it would do to you ("-57", red when lethal), and an off-screen arrow to the landing
  point (the existing offscreen-ESP triangle, made reusable).
- **Fix along the way:** the trace filter returns false with an empty ignore list and compares class names
  by pointer, so other grenades are never ignored.
- Menu toggle: "Grenade warning" next to grenade prediction.
- Effort M (about 150 lines). Estimates only: late-seen grenades get short fuse estimates, and client
  traces can disagree with the server's on bounces.

---

## Also done along the way

- Accuracy: hit chance check could skip at random (missing return), shoot speed gate 34% (the game's accurate limit), accuracy penalty no longer double-stepped by our read (cone was 2-4x too small), landing eye position posed with the real previous pitch.
- Grenades: velocity measured from position updates; every HE/molotov in flight drawn, coloured by threat.
- Menu: Post processing removal, menu scale 100/125/150%.
- Crashes: event-delay walk used a later build's CClientState layout (engine list overflow); fired shots held dangling snapshot iterators (silent access violations). Both fixed; stable build writes Vintage.map for crash offsets.
- Anti-aim: Annihilator (held key) placed against our own resolver's guesses; flips side on hit, respawn and a 2.5-5 s timer.
- ESP: onetap-js style health fade, bold name, LETHAL / hit chance / FAKE flags.
- Logs: 3-4 line `[shot]` blocks with a verdict, `[doubletap]` OK/FAILED.

## Suggested order

1. Phase 0 (one sitting, big accuracy win for little risk).
2. Phase 1 double tap 1.1-1.4, test.
3. Phase 2 quick wins 2.1-2.8, test on real players.
4. Phase 5 grenade prediction (independent; can go any time).
5. Phase 3.1 + 3.2, then 3.3.
6. Phase 4, then 2.9, then 2.10 if hit-rate still needs it.
