# In-game tests

Run the parts your change touches, and the first two sections before every release. You need the 2018 client (1.36.2.9)
and a built `Vintage.dll`; start both with the launcher, or with `scripts\play.ps1` if you have an injector of your own
(`-Injector path\to\inject.exe`).

For logs, turn on **Debug logs** on the Debug tab and set its output to log files. They are written to the game folder:

| File | Holds |
|---|---|
| `log.resolver` | A `[shot]` block for each shot: our side, the target, timing, verdict |
| `log.antiaim` | Shots at you, and every LBY flick |
| `log.doubletap` | Charge, shift, second shot, and the server's answer |
| `log.crash`, `log.error`, `log.ams` | Crashes and engine errors, always on |

Logs hold player names. Rename the players before you share one.

## 1. Guard and loading

- [ ] Start the game yourself **without** `-insecure`. The launcher refuses to inject. With your own injector
      (`scripts\play.ps1 -InjectOnly -Injector path\to\inject.exe`) the box "Launch CS:GO with -insecure." appears, Vintage does
      nothing, the game keeps running.
- [ ] Start it **with** `-insecure`: the menu opens on Insert.
- [ ] Unload from the menu's exit button, then inject again: no crash, and the game looks normal in between.
- [ ] Change map, restart the round, alt-tab: no crash.
- [ ] Close the game while the launcher counts down to the injection: it closes without a crash window.

## 2. Menu and configs

- [ ] Every tab opens. Clicking in the menu doesn't shoot or turn the view.
- [ ] Save a config, change a few things, load it: settings, weapon groups, colours and key binds come back.
- [ ] Binds work with the menu closed, and do nothing while you type in chat or console.
- [ ] Search finds a row by part of its name.

## 3. Offline with bots (`map de_mirage`, `bot_add`)

Bots skip the resolver, so this checks animation, lag compensation and visuals.

- [ ] Bots look normal: no sliding feet or jitter while running, stopping, crouching, jumping and landing.
- [ ] Backtrack chams stay on the bot's real path and end about 200 ms back.
- [ ] World > Removals > Remove > Scope: the lens is gone when you scope in with the AWP.
- [ ] A bot's HE or molotov shows its path, landing mark and timer, and warns when it can reach you.
- [ ] Lag peek, scout, fake lag's On peek on, Resolver debug log on: stand 30 units or more behind a corner, run out at a bot
      and let it fire. The shot's `peek:` line says "hidden from them" and "on-peek choke began", and the shot's packet leaves
      about 16 ms after it, with Auto peek and Retrack peek on too.
- [ ] Saved lineups show on their map, and "Test throw" lands where the lineup says.

Nade lineups (Nades tab, standing on flat ground with a grenade out):

- [ ] Strength at 0, 25, 50, 75 and 100%: Test throw goes further at each step, and twice at the same value lands in the
      same place.
- [ ] Super toss on sets Run + jump, Strength 100% and Throw after jump -7; off puts the old settings back. Test throw jumps just after letting go and flies further
      than the same run without the jump.
- [ ] Run direction: drag the dial to Left side, then type 30 in its readout. Test throw runs that way, aim unchanged.
- [ ] Record throws on: stand still, bunny hop, throw, press E when it lands. The lineup says Recorded movement, its path is
      drawn on the ground, and Test throw lands where the recording did.
- [ ] Only then the Part, Length, Turn and Crouch in this part rows show (Part from two parts up, Length not on a hop). Change
      one, Test throw: the drawn path follows what was really run. Back to Stand: the part rows go away.
- [ ] Press E while Test throw plays a recorded run-up: it stops and no nade is thrown.
- [ ] Copy a recorded lineup, delete it, paste it: it throws the same. Lineups saved before this version still load and throw.

## 4. Anti-aim (third person, Ghost chams on)

- [ ] The ghost faces your fake; with "Ghost shows" on LBY it snaps on each flick.
- [ ] Freestanding beside thick cover: the real head turns behind it and doesn't flicker as you walk around.
- [ ] Fake-walk: no stutter or snap-back.
- [ ] No frame drop with five enemies on screen.
- [ ] Pitch on Half down: third person shows the head tilted half down, not to the floor, standing, moving, crouched, in the
      air and fake-walking. Shoot a few times: the server doesn't kick, and your shots still go where you aim.
- [ ] Pitch on Auto: head to the floor while running, half down when you stop, jump, or fake-walk.
- [ ] Half down against someone whose resolver kept hitting your head: note standing, just stopped, fake walk and air apart.

## 5. Double tap and hide shots

- [ ] With both off, moving and shooting feel normal.
- [ ] Charging while you stand still: no stutter or rubber-banding.
- [ ] Charged, hold fire on a bot: two shots land back to back and the log shows `SECOND SHOT`.
      (An `off` other than 0 is normal there: the server corrects the clock.)
- [ ] AWP and Scout: no second shot; the charge moves you after the shot instead. Revolver: no charge.
- [ ] Hide shots: your model never faces the target on a shot.

## 6. HvH server, real players

- [ ] The resolver mode in the shot log fits what the target does: standing, moving, in air, fake-walking.
- [ ] Override resolver picks the enemy in your crosshair.
- [ ] Misses the log blames on the resolver, against those it blames on spread: note both, and the hit rate.
- [ ] Every shot at a player gets a line on screen: a hit, a miss with its reason, or "No result for the shot at" with why.
- [ ] Take a hit right as you fire and miss: the reason is "being hit first", not spread or occlusion.
- [ ] Stand still just inside a corner so only a sliver of a bot's head shows: it holds until the line clears the corner or
      takes another hitbox, and a kill held 20 ticks logs "walls beside the line". No "blocked by a wall" misses with
      "walls: none, clear line". The same with Hide shots on, and with two bots at the corner.
- [ ] Landing and un-ducking shots, Resolver debug log on: jump, land and shoot within a second, ten times or more, some from
      a ledge, some letting go of duck. The `eye:` lines say "our legs ... used after N matches" from the second landing or so,
      and their "off by" stays within 2. `[legs]` lines are our leg run disagreeing with the server: send the log if they keep
      coming.
- [ ] A teammate standing in the line of fire: it waits or picks another point instead of firing into their back.
- [ ] Peek the same way against players: how many `peek:` lines say "hidden from them", and how often you are hit before your
      shot, against before.

## Report back

Say which check failed and what you saw, with the log lines. The
[bug report form](https://github.com/M41G/vintage-legacy/issues/new/choose) asks for the rest.
