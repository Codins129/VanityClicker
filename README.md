# VanityClicker

A lightweight auto-clicker for Minecraft Java, with an independent left and right clicker,
a strict CPS limit, and optional held-item gating.

## Features

- **Left and right clickers** — separate, each with its own on/off, speed, and hotkey.
- **1–15 CPS** sliders, with a hard 15-CPS ceiling that holds even with jitter enabled.
- **Hold to click** — arm a clicker, then hold its mouse button to fire.
- **Hotkeys** — arm/disarm each clicker with a key you choose (defaults: **Z** left, **X** right).
- **Jitter** — randomizes the timing slightly for a more natural rhythm.
- **MC Only** — when on, clicking and hotkeys work only while Minecraft is focused.
- **Weapons only / Blocks only** — optional gates so the left clicker fires only with a
  sword/axe in hand, and the right only with a block in hand.
- Settings are saved automatically and restored next launch.

## Usage

1. Run `VanityClicker.exe`. A small window appears; drag it anywhere.
2. Click **ON** (or press the hotkey) to arm a clicker, set its **CPS**, then hold that mouse
   button in-game to click.
3. Click the **Hotkey** chip to rebind it (press a key; Esc to clear).
4. **Weapons only / Blocks only**: tick the box on the card. The box turns green once it's
   active in-game.

Footer toggles: **Jitter**, **On Top** (keep the window above others), **MC Only**.

> The Weapons/Blocks gates read your held item from Minecraft, so they need both the game
> running and `vanityagent.dll` kept next to `VanityClicker.exe`.

## Build

Requires [MinGW-w64](https://www.mingw-w64.org/) g++ (64-bit). A JDK (with JNI/JVMTI headers)
is needed only for the held-item gates; without one the app still builds and the rest works.

```powershell
./build.ps1
```

`build.ps1` finds g++ and a JDK automatically. To point it at specific ones:

```powershell
./build.ps1 -Cxx C:/msys64/ucrt64/bin/g++.exe
$env:JDK_HOME = 'C:/Program Files/Java/jdk1.8.0_201'; ./build.ps1
```

Output: `VanityClicker.exe` (and `vanityagent.dll` when a JDK is found).

## DISCLAIMER

- Only use on servers which allow left/right autoclicking