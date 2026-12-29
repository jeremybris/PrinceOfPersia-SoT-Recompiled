# Prince of Persia: The Sands of Time (Xbox) - static recompilation

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

Work in progress native Windows and Linux port of the original Xbox release (USA, title 5553001D), made with
[XboxXBE-Recomp](https://github.com/TGP482/XboxXBE-Recomp) by TGP482. The SDK in `sdk/` is the copy from
[Athelas](https://github.com/Shagg88/Athelas) (MIT), which adds XDK 5558 support. XDK symbols come from the SDK's
signatures and [XbSymbolDatabase](https://github.com/Cxbx-Reloaded/XbSymbolDatabase).

**How to play:** you need your own copy of the Xbox USA release, as a disc image (`.iso`) or as its extracted folder
with `default.xbe`. Put it in the `assets` folder beside `POPSoT.exe` (`POPSoT` on Linux), or pass it with
`--game <path>`.
[RecompLauncher](https://recomplauncher.com) sets it up from `recomplauncher.json`, which every release zip carries
(`release.bat <version>` packs it, with the `seed` folder's shaders and pipelines, recorded from a played game and made ready at the first start, before the game goes on, behind a progress bar). Settings, saves, logs, screenshots and the shader cache are kept beside the exe;
`--data <folder>`, or `RECOMPLAUNCHER_DATA` in the environment, moves all of them to one folder.

No game files are in this project. `assets/`, `generated/` and `analysis/` are made from your own disc and are ignored
by git.

## Status

![title screen](docs/title-screen.png)

- Boots, loads `prince.bf`, the sound banks and 400+ vertex shaders, plays the opening movies and reaches the
  title screen and the profile menu at full speed.
- Movies are shown: each `D3DDevice_UpdateOverlay` presents the game's YUY2 overlay surface as the frame.
- Full-screen passes (bloom, blur) draw right: immediate-mode `XYZRHW` quads are placed in pixels and keep the
  diffuse colour set before the primitive.
- Scenery draws: the game binds static meshes with `SetVertexShaderInputDirect`, which pushes the vertex array
  addresses and formats itself (methods 0x1720 and 0x1760). The runtime reads those and draws from them instead
  of the streams (`DirectInput` in `sdk/runtime/xdk/d3d8.cpp`). Without it only leaves showed, over the game's
  red clear colour. A recorded draw also keeps its own copy of its index list now.
- Recorded push buffers work: the D3D calls made between `BeginPushBuffer` and `EndPushBuffer` (material states,
  mesh draws) are kept and made again by each `RunPushBuffer`. What only the buffer's bytes would carry (fixups,
  dirty-state flushes of functions the runtime does not replace) is approximated.
- Ropes and chains move as they do at 30 frames a second at any frame rate: the amounts their code applies once a
  frame are set for the frames there are (`sub_0005A390` and `sub_002F3BA0` in `src/game/hooks.cpp`).
- The three start-up movies (`ubisoft.int`, `bink.int`, `intro.int`) are skipped (`src/game/hooks.cpp`); set
  `POPSOT_INTROS=1` in the environment to play them. Other movies play as usual.
- Language: the game takes its language from the console's, as on the Xbox, and the recomp menu's Game page sets it
  (`[game] language`, at the next start). The list is the ten most spoken languages: English, Chinese, Hindi,
  Spanish, French, Arabic, Bengali, Portuguese, Russian, Urdu. This disc has English, French and Spanish; the others
  are listed as not available and play in English. At the first start the setting is taken from the computer's own
  language (Windows' display language; `LC_ALL`, `LC_MESSAGES` or `LANG` on Linux) and written to the settings file;
  after that only the menu or the file changes it. `XBE_LANGUAGE=<1-9>` in the environment sets the console's
  language number directly, for testing.
- Recomp settings menu: F10, or Back + Start on a controller, opens it over the game anywhere (a note says so for
  the first seconds of each run). Its Picture page has display mode, resolution and widescreen (these three at
  the next start; HDR too, `[graphics] hdr`, for a screen with Windows HDR on, with sliders for paper white,
   `hdr_paper_white`, 80 to 500 nits, and peak brightness, `hdr_peak`, 0 the screen's own, both at once) bloom (`[graphics] bloom`: Off, the default, leaves out the game's bloom draws; Original keeps its targets at the console's sizes, 320x240 down to 10x7; High and Very High make them twice and four times that; `src/game/pop_bloom.cpp`), soft focus (`[graphics] soft_focus`, off by default, which leaves out the blurred copy of the picture the game lays over itself), HUD opacity (`[graphics] hud_opacity`, 0 to 100 %, 100 the game's own; `sub_0031AF50` in `src/game/hooks.cpp`), background shader compiling (`[graphics] async_shaders`, on: a shader or pipeline a 3D draw first needs is made on background threads and what it draws appears a few frames late, instead of the frame freezing; Direct3D 12 only) and V-Sync, a frame rate cap (Off, 30 to 240 fps; `[display] fps_cap`. On the console the game draws 30 frames a second
   and steps its world by a fixed 1/30 s each; here the step is the time the last frame took, hook `sub_000DB740`
   in `src/game/hooks.cpp`, so it plays at the right speed at any rate), render resolution, anti-aliasing, upscaling and the rest at once. Widescreen draws
  the picture in the screen's own shape, 16:9 to 32:9: the height is what a 4:3 television shows and the sides gain
  what there is room for (`src/game/pop_wide.cpp`), with the render targets as wide as the picture. The game's own main menu has a "Quit Game" row and its pause menu a "Quit to Desktop" row
   (below its own Quit, which goes to the main menu); both close the game at once, without asking. Test runs can
   press controller buttons and take screenshots with the window in the background: `POPSOT_PAD` and `POPSOT_SHOT`
   in `src/game/pop_debug.cpp`. The game's own Options list has a fifth row, "Recomp", that opens
  this menu (`src/game/pop_menu.cpp`: a copy of the Controller row, linked into the list's up and down order).
  It is added to the Options list reached from the main menu; the pause menu's Options in a level is untested.
- Camera and HUD settings (`src/common/extras.cpp`): field of view (`[graphics] field_of_view`, 80 to 140 %), camera
  speed (`[input] camera_speed_x`, `camera_speed_y`, 20 to 200 %) and inversion, HUD position (`[graphics] hud_layout`,
  `edges` or `centre`: the corners of a wide picture, or where a 4:3 television has it) and size (`hud_size`, 50 to
  150 %).
- Films are skipped by holding A, B or Start for a moment, also those the console made you watch, with a ring that
  shows how long (`[game] hold_to_skip`; off: a press, as on the console). Scenes the game plays with its own graphics
  are not films and are not affected.
- Mods: the recomp menu's Mods page lists the mods in the `mods` folder beside the program, turns each on or off at the
  next start (`[mods] enabled`; at first only Essential Fixes is on) and opens the folder. It takes the PoP Mod Manager's `.jtmod`
  files made for The Sands of Time; those for the other games of the series are not shown. The game's own files are
  never changed: the parts a mod replaces are put together in memory at the start (`src/common/mods.cpp`), and a script
  a mod changes runs in the game's own interpreter instead of the version built into the program
  (`src/game/pop_mods.cpp`). Mods that add files of their own, or change the same thing as another that is on, say so in
  the menu and are left out. Included: "Sands of Time Essential Fixes" by Simulatte and dekamaru, from
  [SimulattePoPMods](https://github.com/kaminoer/SimulattePoPMods) (column climbing at high frame rates).
- Xbox Live is answered as "no accounts".
- 81 XDK functions are not located (`tools/make_config.py` lists them); most are not linked into the game.
- Not tried yet: creating a profile, gameplay, saves, sound quality, the two bonus games (`POP1`, `POP2`).

These three fixes are in the runtime copy under `sdk/` (`runtime/xdk/d3d8.cpp`, `runtime/xdk/hle.h`,
`runtime/gpu/vertex.cpp`), not in the game's hook files.

## Notes for the port

- The disc holds three games: `default.xbe` (this port), `POP1/default.xbe` and `POP2/default.xbe`.
- The libraries are XDK 5558, but D3D8 (1.0.5558.4) lays its device out as 5849 does. `config/manual.toml` has the
  evidence; `tools/make_config.py` writes `xdk = 5849` for the layout.
- The game is the Jade engine: one archive (`prince.bf`), movies as Bink (`VIDEO/*.int`).

## Linux

The Linux build is the same game on an SDL window, with Vulkan as its only renderer (Vulkan 1.2, x86-64, glibc 2.35
or newer: Ubuntu 22.04, Debian 12, Fedora 36, SteamOS 3 and later). The window is SDL's (X11 or Wayland), sound goes
through PipeWire, PulseAudio or ALSA, and controllers through SDL as on Windows. It is new: so far it has only been
run on X11 with a software Vulkan driver, without a controller or a sound device. Run it as
`./POPSoT --game <your .iso or folder>`; the options, the settings file, the recomp menu (F10) and the keys are the
same as on Windows. HDR, the D3D12 renderer and Discord presence are Windows only. On a case-sensitive disk the game's
folder can keep the names the disc has.

`./build.sh` builds it (the packages it needs are listed at its top) and `./release.sh <version>` packs
`POPSoT-<version>-Linux-x64.tar.gz`. The Linux host is `sdk/runtime/posix/`: `host_sdl.cpp` (window, events, the
program's entry), `audio_sdl.cpp` (sound output) and `compat/` (the few Win32 names the shared code uses).

## Building

Needs Visual Studio 2022 Build Tools (C++), LLVM clang, CMake, Ninja, Python 3 with `capstone`.

1. Extract the disc: `python tools/xiso.py <image.iso> extract assets`
2. Scan symbols into `analysis/` (see the header of `tools/make_config.py`), then `python tools/make_config.py`
   writes `config/game.toml`.
3. `tools\env.bat cmake --preset release` then `tools\env.bat cmake --build out\build\release`.

Windows' 260 character path limit breaks the dependency downloads in a deep folder: keep the project, or at least the
build folder (`-B <short path>`), near the drive root.

`tools/run.ps1` runs a timed boot test and prints the log. `src/game/hooks.cpp` has a `TRACE_FUNC` macro for tracing a
guest function, and reports the caller when the game falls into its "damaged disc" screen.

## License

This port is under the [MIT license](LICENSE). It is built on
[XboxXBE-Recomp](https://github.com/TGP482/XboxXBE-Recomp) by TGP482, also MIT.
The SDK in `sdk/` and what it includes keep their own licenses: `sdk/LICENSE` and `sdk/THIRD_PARTY.txt`.

The license does not cover the mods in `mods/`, which belong to their authors, or anything that comes from the game
itself, which belongs to Ubisoft.
