<p align="center">
  <img src="assets/vintage-banner.svg" alt="Vintage Legacy: community HvH client" width="820">
</p>

<p align="center">
  <b>A community hack-vs-hack client for the 2018 CS:GO legacy build.</b><br>
  Heavily rewritten for accuracy, and limited to insecure HvH servers by design.
</p>

<p align="center">
  <img alt="Version 1.2.0" src="https://img.shields.io/badge/version-1.2.0-141821">
  <img alt="CS:GO 1.36.2.9" src="https://img.shields.io/badge/CS%3AGO-1.36.2.9%20(2018)-4C8DFF">
  <img alt="C++" src="https://img.shields.io/badge/C%2B%2B-latest-141821?logo=cplusplus&logoColor=white">
  <img alt="Windows x86" src="https://img.shields.io/badge/Windows-x86-4C8DFF?logo=windows&logoColor=white">
  <img alt="-insecure only" src="https://img.shields.io/badge/servers-%E2%80%91insecure%20only-4C8DFF">
</p>

Vintage is a ragebot, resolver, anti-aim and visuals suite for the March 2018 CS:GO client (patch 1.36.2.9). It is made
for HvH ("hack vs hack"): servers started with `-insecure`, where everyone has agreed to play against cheats. Features,
changelog and full credits are on the **[website](https://m41g.github.io/vintage-legacy/)**.

Much of it was written with an AI model and tested by hand in game, so read it before you trust it.

<p align="center">
  <img src="assets/menu.png" alt="The Vintage menu on its Anti-aim page: tabs on the left, toggles and sliders in cards" width="720"><br>
  <sub>The menu, as the website's live preview shows it</sub>
</p>

## Download

1. Get `Vintage.zip` from the **[releases page](https://github.com/M41G/vintage-legacy/releases)**, the only official
   source, and unzip it.
2. Start Steam and sign in, run `vintage-launcher.exe` and press **Launch**. It finds the 2018 client, starts it with
   `-insecure` and loads Vintage. You need your own copy of build 1.36.2.9.
3. Press **Insert** in game for the menu.

If the launcher says dependencies are missing, press Install. If it still asks for `d3dx9_43.dll`, install Microsoft's DirectX End-User Runtimes (June 2010).

## Build

You need Visual Studio 2022 Build Tools with the C++ desktop workload. In a Developer PowerShell for VS 2022:

```powershell
git clone https://github.com/M41G/vintage-legacy.git
cd vintage-legacy
powershell -ExecutionPolicy Bypass -File scripts\get-d3dx.ps1
msbuild "CSGO SDK\CSGO SDK.vcxproj" /p:Configuration=stable /p:Platform=Win32
```

That makes `CSGO SDK\stable\Vintage.dll`; pick it in the launcher with Browse. Building the launcher itself (Rust) is
covered in [contributing](.github/CONTRIBUTING.md#build).

## Limits

- Build 1.36.2.9 only. No CS2, no other CS:GO version.
- It refuses to run unless the game was started with `-insecure`.
- No anti-cheat evasion, no `sv_pure` bypass, no obfuscation.
- Nothing that attacks other players' PCs or the server.
- Free and open: no licensing, no accounts.

## Docs

- [Plan](docs/PLAN.md): what is done and what is still open
- [Testing](docs/TESTING.md): in-game checklists
- [Research](docs/RESEARCH.md): notes on netcode tricks, resolvers and anti-aim
- [Comparison](docs/COMPARISON.md): Pandora next to csgo-legacy, and what was ported

## Contributing

Bug reports, ideas and pull requests are welcome. Start with [contributing](.github/CONTRIBUTING.md) and the
[code of conduct](.github/CODE_OF_CONDUCT.md). Something that could harm a user's PC goes through the
[security policy](.github/SECURITY.md).

## Credits and license

Built on Pandora, from Qualize's [Qualize/pastedora](https://github.com/Qualize/pastedora), whose history is kept in
this repo. Everyone else whose work or ideas helped is in the
[website's credits](https://m41g.github.io/vintage-legacy/#credits).

There is no LICENSE file: Pandora was published without one, so this repo can't grant one either.
