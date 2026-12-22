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
- [ ] Saved lineups show on their map, and "Test throw" lands where the lineup says.

## 4. Anti-aim (third person, Ghost chams on)

- [ ] The ghost faces your fake; with "Ghost shows" on LBY it snaps on each flick.
- [ ] Freestanding beside thick cover: the real head turns behind it and doesn't flicker as you walk around.
- [ ] Fake-walk: no stutter or snap-back.
- [ ] No frame drop with five enemies on screen.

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

## Report back

Say which check failed and what you saw, with the log lines. The
[bug report form](https://github.com/M41G/vintage-legacy/issues/new/choose) asks for the rest.
