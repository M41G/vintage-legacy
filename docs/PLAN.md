# Vintage: plan

What was planned from the released 2018 sources, and where it stands as of 1.2.0. The finished work is described day by day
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

- **LBY pattern resolver** (idea from Mutiny). Record LBY against the eyes, and against the previous LBY, at each update.
  When a difference repeats within 10 to 15 degrees, predict the next one from it, before the brute force guesses.
- **Real yaw from blood** (idea from Mutiny). On a hit, rewind and turn the model until the reported hitgroup matches the
  server's blood point. The strongest evidence there is, but about 270 bone setups per hit.

Current focus: the resolver, from real match logs.

## Facts worth keeping

- `m_nExplodeEffectTickBegin` does not exist in this build. That a grenade went off has to come from the entity going away
  (HE, flash) or stopping (smoke).
- No spawn time is networked for grenades, so one first seen late gets a short fuse estimate.
- The server never backtracks past a teleport, and ignores a rewind time more than 200 ms from its own estimate of your
  latency.
- The game's accurate-speed limit is 34% of the weapon's top speed.
- Event-delay and `CClientState` layouts from later builds are wrong here and crash the engine.
