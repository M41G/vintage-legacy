# Research notes: netcode tricks and resolver ideas

Public forum threads read for ideas (UnknownCheats, CS:GO section). Code there is short snippets posted
by their authors; we take the ideas and write our own. Dates matter: this client is 1.36.2.9 (March 2018,
LBY era), so 2019+ ideas need checking against it before we rely on them.

## Fake duck (2019–2021; nothing public before 2019)

Vintage had one from 2026-12-17 to 2026-12-20, then dropped it. The notes stay for reference.

- **How it works:** choke a full cycle (12–14 ticks) and hold `IN_DUCK` only for part of it, so the
  server simulates the crouch but the sent tick shows a standing head. Switch point = choke limit / 2,
  not a hardcoded 7 (threads 339021, May 2019; 395607, May 2020).
- **`IN_BULLRUSH` is required:** setting it on every fake-duck command removes the duck-spam slowdown, so
  crouch and stand stay full speed every cycle. Without it fake duck degrades (395607). It also appears in
  the Sep 2018 rapid-fire code (300162).
- **Only fire from standing height:** don't shoot while `m_flDuckAmount` is still high, or the bullet
  leaves from crouch height and passes under the target. Better: shoot once the duck amount has fallen
  enough (371274, Jan 2020).
- **Variant ("FakeDuck 2.0"):** stay crouched, scan targets from standing eye height
  (`eye.z + 18 * duckAmount`) with autowall, and only stand to shoot when a target is hittable (449683,
  Apr 2021).
- **Visual:** draw the local model's head at the height the server sees, using
  `GetPlayerViewOffset(duck/stand)` from game movement (331320, Apr 2019).

## Hide shots (2022; nothing public before 2019)

Vintage's own hide shots works differently: no shift, the shot is held back and sent behind the next tick's anti-aim angle.

- Hide shots shifts tickbase about **-6** ticks on a shot, where double tap shifts about **+12**, so the
  shot tick's real angles aren't what enemies record (500433, May 2022).
- They share the server's `sv_maxusrcmdprocessticks` budget: after a double tap, hide shots fails until
  that budget is recharged (500433).

## Double tap / tickbase (built, see `TickbaseShift.cpp`)

- **Original public rapid fire, 19 Sep 2018 (300162):** alternates sending 1 tick and a batch of
  `shift + 2` ticks; shifting more than 13 ticks needs the client's max user-commands raised.
- From the onetap author's notes on how the server counts commands: fake commands only need to be counted, not run.

## LBY resolver (in the target era)

- **Breaker detection by LBY delta, 21 Jan 2018 (255990):** if the current LBY is far (more than about
  100–120 degrees) from the last moving LBY, the player runs a breaker: stop trusting last-move. The
  posted code is untested and buggy; only the idea is useful.
- **Legacy 2018 resolver advice (702934, 2025):**
  - **Layer 3, activity 979** (balance adjust) plays when the body flicks past about 35 degrees: a direct
    breaker signal in data we already receive. Supremacy (a 2018 cheat) uses the same 979.
  - **Use the animation tick's flags, not the newest tick's:** with a long choke, the networked ground
    flag can belong to a later tick than the one being animated, which puts jumpers and landers in the
    wrong resolver mode.
  - Study the animstate's `SetupVelocity` (LBY and layer 3), `SetupMovement` and `SetupAliveLoop`.

## Other 2018 projects

- **stickrpghook** (UC cs-go-releases 399376, Jun 2020): author-released 2018 HvH source with basic LBY
  backtracking; the author says the interfaces and hooks were pasted, and users reported crashes. Source
  sits behind a UC login (download 29959). Low value next to supremacy-reborn and csgo-legacy.
- **FamilyHook**: no source anywhere public. Nothing on GitLab (API search for familyhook, family-hook,
  "family hook"), nothing on UnknownCheats. It ships as a prebuilt download through its Discord and Hack
  vs Hack forum threads; its Discord also runs hvhlegacy.info, a live list of 2018 HvH servers.

## FamilyHook anti-aim (static read of its DLL, author's permission; ideas only)

Read from disassembly, never run. Defaults are the menu's slider defaults; configs can change them.

- **LBY timer:** the game's own rule (moving: update every 0.22 s; standing: 1.1 s, only when feet are > 35 from eyes).
- **Break:** aims LBY at real ± `body_value` (default 60) only for the directions picked in "fake body";
  keeps the current LBY when the target is within lock range (default 45), or with "maintain" when real is
  already > 35 from it. "Delay body flick" holds LBY for 0.75 s after stopping.
- **Flick tick:** eye yaw set to the target, pushed to at least 36 + 100·dt from the feet ("FORCING LBY SHIFT").
- **Twist (standing):** forces a send 5 ticks before the update, then swings the eyes to real ± max and a
  pre-flick point ± 1.1·max so the server's feet are dragged before the flick.
- **lby twist:** real tilted by `lby_avoid_stand` (default 40); held within 34.9 of LBY so LBY never updates.
- **Sent fake:** LBY itself when real is > 35 from LBY or in air; otherwise another direction ± up to 15 jitter;
  uniform random ±180 when fake-walking or on "random"; running sends real (no fake).
- **Air twist:** yaw ≥ 45 (default) away from velocity + 180, LBY, previous yaw and the target angle.

| Server shows | Real head |
|---|---|
| Standing, LBY flicks every 1.1 s by about 60 | LBY ± 60, side unknown |
| Standing, sent yaw = LBY | more than 35 from LBY, most likely LBY ± 60 |
| Standing, LBY unchanged well past 1.1 s | within about 35 of LBY (40 with lby twist) |
| Fake-walking, sent yaw random | away from the shooter, or ± 90 of that |
| Running | sent yaw is real |
| In air, sent yaw = takeoff LBY | ≥ 45 from LBY and from velocity + 180; default away from the shooter |

Unconfirmed: the direction finder's side choice (decides the sign of every break), dropdown defaults, what
"raises model height" means.

## Thread index

| ID | Title | Date |
|---|---|---|
| 255990 | [Source] Detecting lby breaker // ayyware resolver | Jan 2018 |
| 300162 | [Source] Rapid Fire - Tickbase manipulation | Sep 2018 |
| 331320 | [Source] real fakeduck chams | Apr 2019 |
| 339021 | [Release] fake duck | May 2019 |
| 371274 | [Source] Perfect Fake Duck Accuracy | Jan 2020 |
| 395607 | [Release] fakeduck | May 2020 |
| 449683 | [Discuss] FakeDuck 2.0 | Apr 2021 |
| 500433 | [Help] Tickbase manipulation issues | May 2022 |
| 702934 | [Question] Resolver Legacy 2018 CSGO | 2025 |

URL pattern: `https://www.unknowncheats.me/forum/counterstrike-global-offensive/<ID>-<slug>.html`.
