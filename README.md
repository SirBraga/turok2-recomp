# Turok 2: Recompiled

[Português](README.pt-BR.md)

[![release](https://img.shields.io/badge/release-Beta4-orange)](https://github.com/SirBraga/turok2-recomp/releases/tag/Beta4)
[![platform](https://img.shields.io/badge/platform-Windows%20x64-0078D6)](https://github.com/SirBraga/turok2-recomp/releases)
[![renderer](https://img.shields.io/badge/renderer-Vulkan%20%2F%20OpenGL-lightgrey)](#visuals)

**Turok 2: Seeds of Evil** (Nintendo 64, USA 1.0) running natively on Windows, with your own ROM: the full campaign, local multiplayer with bots, mouse and keyboard, widescreen and high frame rates.

**[Download Beta4 for Windows](https://github.com/SirBraga/turok2-recomp/releases/download/Beta4/Turok2-PC-offline.zip)** · [Release notes](https://github.com/SirBraga/turok2-recomp/releases/tag/Beta4) · [Report a bug](https://github.com/SirBraga/turok2-recomp/issues)

> **This is a beta.** Expect bugs, and keep a copy of your saves.

---

## How to play

1. Download `Turok2-PC-offline.zip` and extract it to a new folder.
2. Open `Turok2Launcher.exe`.
3. Click **Import ROM...** and pick your Turok 2 USA ROM (`.z64`, `.v64` or `.n64`), or drop the file on the window. You only do this once.
4. Choose your options and click **PLAY**.

Saves, settings and logs stay in `%APPDATA%\turok2`, so a new version keeps your progress.

### Required ROM

The ROM is **not** included and never will be. Dump it from a cartridge you own.

| Field | Value |
| --- | --- |
| Game | Turok 2: Seeds of Evil |
| Region | USA 1.0 |
| Cartridge ID | `NT2E` |
| Size | 32 MB |
| SHA1 | `fb0400f21e3f043939ab56500c7b12a3231006f1` |

---

## What is in Beta4

- **Skip any cutscene:** hold the left mouse button for 2 seconds. A progress ring appears in the bottom right corner.
- **Remaster visuals:** presets and live sliders in the F10 menu.
- **High frame rates:** original, 60 Hz, 120 Hz or your monitor's refresh rate. The game itself updates at that rate; there is no frame interpolation.
- **Widescreen:** 4:3, 16:9, 16:10, 21:9, 32:9, or automatic from the window size.
- **Local multiplayer:** 1 to 4 players in split screen, plus up to 8 bots with four difficulty levels.
- **English and Brazilian Portuguese:** subtitles now stay on screen until the line ends.
- **Mouse look:** raw input, with no acceleration or smoothing.

Online and LAN play are in development and **disabled in this release**.

### Visuals

Press **F10** in the game to change the look:

| Preset | What it does |
| --- | --- |
| **Original N64** | Keeps the original look |
| **Remaster** (default) | Bloom, anti-aliasing, sharpening, contrast, longer view distance, stronger lights and particles |
| **Cinematic** | A more stylized version of the same effects |
| **Custom** | Your own values |

Vulkan is the default renderer and needs a Vulkan 1.3 driver. Without one, the game uses OpenGL, but the post-processing effects require Vulkan.

---

## Default controls

| Action | Keyboard and mouse | Gamepad |
| --- | --- | --- |
| Move | W A S D | Left stick |
| Look | Mouse or arrow keys | Right stick |
| Fire | Left click or Ctrl | Right trigger |
| Scope / alternate ammo | Right click | |
| Jump | Space | Left trigger or right shoulder |
| Weapon wheels | Hold Q / E | Hold A / B (Xbox) |
| Previous / next weapon | Mouse wheel up / down | |
| Pick a weapon | 1 to 9, 0 | |
| Map | Tab | Left shoulder or Back |
| Pause | Esc or Enter | Start |
| Skip a cutscene | Hold left click for 2 seconds | |
| Show the controls | F1 | |
| Free / capture the mouse | F2 | |
| Settings | F10 | |
| Fullscreen | F11 | |

You can change the bindings in the launcher.

---

## Reporting a bug

[Open an issue](https://github.com/SirBraga/turok2-recomp/issues) with the release, the level, what you were doing and whether it happens again. If the game crashed, attach the files from `%APPDATA%\turok2\logs`. Do not attach the ROM or `turok2.o2r`: both contain game data.

---

## Two versions, one repository

| | Native port | Recompilation |
| --- | --- | --- |
| **Releases** | Beta4 | Beta, Beta2 and Beta3 |
| **Executable** | `Turok2Launcher.exe` | `Turok2Recompiled.exe` |
| **How it works** | Decompiled C built for PC, on libultraship | MIPS code translated to C with N64Recomp, on RT64 |
| **Source** | Not in this repository | This repository |

The code here, and the builds made by GitHub Actions, are the **recompilation**. Building this repository does not produce Beta4. The "Source code" files GitHub attaches to the Beta4 release are also the recompilation.

### Building the recompilation

You need Visual Studio 2022 or later with Desktop C++, and CMake.

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build-windows.ps1
```

The result goes to `dist\Turok2Recompiled\`. GitHub Actions also produces a `Turok2Recompiled-windows-x64` artifact.

```text
projects/turok2-decomp/   game port, recompiled functions, patches, launcher
tools/N64Recomp/          static recompiler
tools/N64ModernRuntime/   runtime
tools/rt64/               renderer
tools/RecompFrontend/     menus and input
scripts/build-windows.ps1 local Windows package
```

---

## What comes next

- [ ] Online and LAN multiplayer
- [ ] More bug fixing across the campaign
- [ ] HD texture packs and mod support
- [ ] Look into Turok 3 and Armorines, which share the same engine family

---

## A note from the author

I am a huge **Turok 2** fan. This is the N64 game I never really put down: the Hub, the Port of Adia, the energy totems, the War Blade, the way the soundtrack hits when you drop into a new world. I wanted it on PC with your own ROM, a native window, a real mouse, widescreen, and a frame rate the original hardware could not offer.

I am building it because I love the game, not because it is finished. Play it. Break it. Tell us what broke.

— **Pedro Braga** ([@SirBraga](https://github.com/SirBraga))

---

## Credits

- [mgrz18/turok2-decomp](https://github.com/mgrz18/turok2-decomp): the Turok 2 decompilation the native port is built on
- [libultraship](https://github.com/Kenix3/libultraship): the native port's platform layer
- [Drahsid/turok3](https://github.com/Drahsid/turok3) and [LibTEngine](https://github.com/Drahsid/LibTEngine): research on the same engine family
- [N64Recomp](https://github.com/Mr-Wiseguy/N64Recomp), [N64ModernRuntime](https://github.com/N64Recomp/N64ModernRuntime), [RT64](https://github.com/rt64/rt64) and [RecompFrontend](https://github.com/N64Recomp/RecompFrontend): the base of the recompilation
- [splat](https://github.com/ethteck/splat), the N64Brew community, Kaiser / Turok EX, and everyone who kept Turok alive

Full notes: [`projects/turok2-decomp/CREDITS.md`](projects/turok2-decomp/CREDITS.md).

---

## Legal

Turok 2: Seeds of Evil and all original game assets belong to their rights holders. This project is not affiliated with them and does **not** distribute the ROM.

The reverse-engineering work in this repository is released under [CC0 1.0](projects/turok2-decomp/LICENSE), unless a vendored dependency says otherwise.
