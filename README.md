# Terrordrome Arcade

An arcade conversion and native modernization of *Terrordrome: Rise of the Boogeymen* (built on the `2dfmDecomp` nonmatching C runtime of *2D Fighter Maker 2nd*), featuring Mortal Kombat / arcade cabinet mechanics, true widescreen support, smooth high-refresh motion smoothing, Direct3D 11 CRT shaders (including CRT-Royale), SDL3 controller/audio support, and a clean-room installer.

> **No original copyrighted Terrordrome assets are included in this repository or its releases.**
> `Install.exe` extracts the required game data directly from your own copy of the free `Terrordrome_2_10_3.exe` installer (read-only; the original installer is never executed).

---

## Key Features

- **Arcade Cabinet Flow**: Coin/credit system, free play, 1P/2P solo or versus play, mid-match challenger interrupts (`HERE COMES A NEW CHALLENGER`), `RE-ANIMATE?` continue countdown, attract mode with CPU demo fights, high score table, and `CHOOSE YOUR NIGHTMARE` (Novice / Warrior / Master arcade ladders).
- **Mortal Kombat-Style Mechanics**:
  - `FINISH HIM!` with both **Original Finishers** and **14 custom fatalities** (plus stage fatalities).
  - **Fatalities: Easy / Normal** — single-button Easy mode or classic MK directional + button Normal commands.
  - **MvC-Style 1-Bar Supers**, MK-style Uppercuts (`D + HP`), Run (`F, F`), Super Jump, Kombat Kodes, and optional fighting mechanics fixes (`mech.c`: input leniency, button sync, combo scaling, infinite protection, throw escape, corner push-out).
- **True Widescreen & Smooth Rendering**:
  - Live aspect ratio switching (`4:3`, `3:2`, `16:10`, `16:9`, `21:9`, `AUTO`) with aspect-scaled fighter spacing and camera bounds.
  - **Motion Smoothing**: Exact `QueryPerformanceCounter` fixed-timestep interpolation for smooth 60 / 120 / 144 / 240 Hz movement and stage scrolling.
  - Optional **Stage Vignette** toggle (`ON` / `OFF`).
  - **Direct3D 11 CRT Presenter**: Clean, Flat CRT, Curved CRT, and **CRT-Royale** (`Flat`, `Curved`, `Arcade`) via the ReShade FX compiler.
- **Operator Menu (`F2`) & Move List**:
  - Full live-editable settings, controller setup wizard (`SDL3` + `gamecontrollerdb.txt`), input test, bookkeeping, and a built-in **Move List** for all 14 fighters (resumes active matches when closed).
  - `Alt+Enter` or `F4` toggles borderless fullscreen / windowed mode; `F12` saves screenshots.

---

## Installing a Release

1. Download and unzip the release archive.
2. Place your copy of `Terrordrome_2_10_3.exe` (version 2.10.3) into the `original\` folder.
3. Run `Install.exe`. It verifies and unpacks the required files into `game\` alongside `Terrordrome_Arcade.exe` and `SDL3.dll`.
4. Launch `Terrordrome_Arcade.exe` (Windows 10 / 11).

Running `Install.exe` again verifies and repairs an existing installation. Everything is portable — nothing is written to the registry or AppData.

---

## Building from Source

### Requirements
- **[llvm-mingw](https://github.com/mstorsjo/llvm-mingw)** (`ucrt-x86_64` package, clang 19+ for C23 `#embed`; `i686-w64-mingw32-clang` builds the 32-bit x86 target).
- **[SDL3 mingw development package](https://github.com/libsdl-org/SDL/releases)** (`SDL3-devel-*-mingw`, `i686-w64-mingw32`).
- **Python 3** (only needed for `tools/make_payload.py` to package `Install.exe`).

### Build Command
```sh
CC=i686-w64-mingw32-clang SDL=<path-to-SDL3>/i686-w64-mingw32 ./build.sh
```

Outputs:
- `build/Terrordrome_Arcade.exe` (stripped release binary; requires `SDL3.dll` next to it)
- `build/Terrordrome_Arcade.dbg.exe` (unstripped debug copy for crash address lookup)
- `build/Install.exe` (clean-room installer carrying the built payload)

See [BUILD.txt](BUILD.txt) for architecture details and test environment variables (`TD_TEST`, `TD_WIDE`, `TD_SMOOTH`, `TD_QA`, `TD_PERF`).

---

## Credits & Licenses

- **Base Engine**: `2dfmDecomp` (nonmatching branch) by evenclosercombat (*2D Fighter Maker 2nd* runtime).
- **ReShade FX Compiler (`fx/`)**: BSD 3-Clause (`fx/LICENSE.md`).
- **CRT-Royale Shader**: Alex Gunter / TroggleMonkey (GPL / ReShade port).
- **Single-Header Libraries**: `stb_truetype.h` and `stb_image.h` (public domain).
- **Fonts**: Creepster & Press Start 2P (SIL OFL 1.1).
- **Controller Database**: `gamecontrollerdb.txt` (zlib license).
