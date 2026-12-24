# Vintage: plan

What was planned from the released 2018 sources, and where it stands as of 1.3.0. The finished work is described day by day
in the [changelog](https://m41g.github.io/vintage-legacy/#changelog); credits are on the same site.

Sources read: OneTap v1 (Panguins), Vader.tech, Mutiny, Haskihook, supremacy-reborn. Ideas only, written again for this
client. Their evasion code is left out everywhere.

## Phases

| Phase | State | What came of it |
|---|---|---|
| 0. Bugs in our own code | Done | Teleport records, LBY timing, fake lag triggers, move data that was never cleared |
| 1. Double tap | Done | Tickbase shift with charge and recharge. Fast guns get a second shot; slow ones use the charge to move after the shot. Traced in `log.doubletap`. Hide shots and air jump came later |
| 2. Resolver | Mostly done | Standing, moving, air and fake-walk modes, flick prediction, learning from hits, missed angles ruled out. Two ideas open, below |
| 3. Lag compensation | Done | Records judged by the server's own rules, lag breakers shot or predicted, "Prefer backtrack" for an easier older record |
| 4. Anti-aim and movement | Done | Freestanding that also uses walls, pre-flick, fake-walk that stops in time. Fake duck was built, then removed on 2026-12-20 |
| 5. Enemy grenades | Done | Path, landing mark, timer and HE damage for every grenade in flight |

## Still open

- **Real yaw from a hit point** (idea from Mutiny, who used the blood). Built on 2026-12-24 from `bullet_impact`, which is the exact
  point where the bullet entered them: five poses per shot instead of 270 (`HitPointMath.hpp`). Not tested in game. The shot
  report's `hit point:` line shows how often it is right on yaws we could see; it teaches patterns only after 6 at 80%.

Dropped:

- **LBY pattern resolver** (idea from Mutiny). Tested on 2026-12-24. In the logs the predicted yaw agreed with misses more than
  with hits (4 of 36 hits, 18 of 101 misses), and in the simulator it gained nothing and lost up to 19 of 65 against one anti-aim.

Current focus: the resolver, from real match logs.

## Facts worth keeping

- `m_nExplodeEffectTickBegin` does not exist in this build. That a grenade went off has to come from the entity going away
  (HE, flash) or stopping (smoke).
- No spawn time is networked for grenades, so one first seen late gets a short fuse estimate.
- The server never backtracks past a teleport, and ignores a rewind time more than 200 ms from its own estimate of your
  latency.
- The game's accurate-speed limit is 34% of the weapon's top speed.
- Event-delay and `CClientState` layouts from later builds are wrong here and crash the engine.
