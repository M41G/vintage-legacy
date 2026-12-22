# Contributing to Vintage

Thanks for wanting to help. Vintage is a hobby project for one old game build, so small, focused changes work best.
For anything bigger than a fix, open an issue first so nobody builds something that can't be merged.

## What is welcome

- Bug fixes, with what was wrong and how you know it's fixed.
- Work on the resolver, anti-aim, lag compensation, accuracy, visuals, nades, movement and the menu.
- Shot logs from real HvH matches. Rename the players in them first.
- Clearer docs.

## What gets refused

These limits keep Vintage among players who agreed to it. They aren't up for discussion:

- Anti-cheat evasion of any kind: VAC bypasses, hidden threads, direct syscalls, manual mapping, stealth injection.
- `sv_pure` or file-check bypasses.
- Obfuscation: encrypted strings, hidden imports, packers.
- Anything that attacks other players or servers: crashers, remote code, denial of service.
- Paid or gated versions: licensing, HWID locks, logins, loaders that download the cheat.
- Support for any other game build, including CS2. Vintage is for CS:GO 1.36.2.9 only.
- Removing or weakening the `-insecure` check. The build fails without it.
- Stealing names or clan tags, or getting around the game's text filters.

## Build

You need Visual Studio 2022 Build Tools with the C++ desktop workload (v143 toolset, Windows 10 SDK).
In a Developer PowerShell for VS 2022, from the repo folder:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\get-d3dx.ps1    # once: fetches Microsoft's D3DX9 package
msbuild "CSGO SDK\CSGO SDK.vcxproj" /p:Configuration=stable /p:Platform=Win32 /m /v:m /nologo
msbuild "CSGO SDK\CSGO SDK.vcxproj" /p:Configuration=Debug /p:Platform=Win32 /m /v:m /nologo
```

The DLL lands in `CSGO SDK\stable\Vintage.dll`. Both configurations must build with 0 errors.

The launcher is a separate Rust program, needed only if you change it or want to start a build with it:

```powershell
rustup target add i686-pc-windows-msvc    # once
cd tools\launcher
cargo build --release
```

It finds the `Vintage.dll` you built by itself.

## Before you open a pull request

- **Check offsets against the real client.** Offsets, signatures, netvars and vtable slots from the internet are often
  for another build. Look them up in the 1.36.2.9 `client.dll` or `engine.dll` and say how you checked.
- **Test your maths.** Angles, rays, eye heights, spread and timing belong in a small header, such as
  `Features/Rage/ResolverMath.hpp`. Write a short `.cpp` that includes only that header and checks it with `assert`,
  build it with `cl /std:c++latest /EHsc test.cpp`, run it, and paste it into the pull request.
- **Test in game** where you can, on a `-insecure` server, and say what you tried. If you couldn't, say that too.
- **New settings** need a row in `CSGO SDK/Vintage/defs.cpp`.
- **Keep the change small** and in the style of the code around it. No new dependencies.

## Commit titles

Start with the area, then say what changed: `Resolver: choke count on long chokes`, `Launcher: refuse to inject twice`.
Put details in the body as `- ` points. Use `Site:`, `README` or `Docs:` for work that isn't the cheat.

The website's changelog is made from the maintainer's commit messages by `scripts/site-changelog.py`. Leave out email addresses, local
paths and other cheats' names. Credit those in the pull request instead.

## Sources and credit

- Say where an idea came from. It gets a line in the credits on the website.
- Only use sources their authors released. Take the idea and write your own code.
- No leaked source (that includes Valve's leaked engine code), and nothing from dumped or cracked cheats.

## License

There is no LICENSE file. Pandora, the base of this project, was published without one, so this repo can't grant a
license either.

Please also read the [code of conduct](CODE_OF_CONDUCT.md). Problems that could harm a user's PC go through the
[security policy](SECURITY.md), not a normal issue.
