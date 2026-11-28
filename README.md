# nth06

[![License: GPL-3.0](https://img.shields.io/badge/license-GPL--3.0-blue.svg?logo=gnu&logoColor=white)](LICENSE)
[![Platform: TI-Nspire + Ndless](https://img.shields.io/badge/platform-TI--Nspire%20%2B%20Ndless-blue.svg)](docs/building.md)
[![Status: v0.1](https://img.shields.io/badge/status-v0.1-orange.svg)](docs/status.md)

**English** | [简体中文](README.zh-CN.md)

Unofficial port of *東方紅魔郷 ～ the Embodiment of Scarlet Devil* (TH06) to the TI-Nspire CX / CX CAS.

The game logic comes from the reverse-engineered [th06](https://github.com/happyhavoc/th06) sources, by way of
[th06-sdl2](https://github.com/CNTianQi233/th06-sdl2). The platform layer — display, input, timers, file I/O —
and the 320×240 software rasterizer that draws every pixel on a 132 MHz ARM9 are written from scratch.

<table width="100%" align="center">
  <tr>
    <td width="33%" align="center" valign="center"><img src="docs/img/title.png" alt="Title screen" width="100%"></td>
    <td width="33%" align="center" valign="center"><img src="docs/img/stage.png" alt="Stage play" width="100%"></td>
    <td width="33%" align="center" valign="center"><img src="docs/img/menu.png" alt="Main menu" width="100%"></td>
  </tr>
  <tr>
    <td width="33%" align="center" valign="center"><sub>Title</sub></td>
    <td width="33%" align="center" valign="center"><sub>Stage 1</sub></td>
    <td width="33%" align="center" valign="center"><sub>Menu</sub></td>
  </tr>
</table>

## State

v0.1 boots, plays the intro, the title screen, the menus, and stage 1. The in-stage frame rate is in the single
digits; menus are much faster. Audio is stubbed out. Stage 2–6, Extra, replays, and saving are untested, and the
result screen has a known heap corruption. The full list is in [status](docs/status.md).

## Documentation

| Document | Contents |
|---|---|
| [Quickstart](docs/quickstart.md) | Install on the calculator, game data, controls |
| [Building](docs/building.md) | Ndless SDK, toolchains, host simulator, asset and font generation |
| [Architecture](docs/architecture.md) | Platform layer and rasterizer internals |
| [Status](docs/status.md) | Implemented, partial, missing, known bugs, hardware limits |
| [Parity](docs/parity.md) | Pixel comparison against the 640×480 PC original |
| [Upstream](docs/upstream.md) | Relationship to th06 and th06-sdl2 |

## Layout

```text
src/        platform layer, rasterizer, game logic (104 files)
include/    minimal SDL2-compatible headers the game code expects
host/       host simulator entry point, timing and input shims
tools/      build.py, build_sim.py, zehn.py, pbg3.py, prep_assets.py
tns/tools/  genfont.py, generates the 12x12 UI font blob
docs/       the documents above
release/    the v0.1 binary
```

## License

[GPL-3.0](LICENSE) covers everything in this repository: the platform layer, the rasterizer, the host simulator,
the tools, and the docs. The game-logic files in `src/` are modified from
[th06](https://github.com/happyhavoc/th06) and [th06-sdl2](https://github.com/CNTianQi233/th06-sdl2); both upstreams
are CC0-1.0, so publishing the combined tree under GPL-3.0 is permitted.

The licence covers code only. Game archives, fonts, and audio are **not** distributed here and are not covered by
it - you supply the game data from your own copy. The v0.1 binary embeds a 12x12 bitmap generated from
Fusion Pixel Font 12px, which stays under OFL-1.1 (`docs/third-party/OFL-fusion-pixel.txt`).

*東方紅魔郷 ～ the Embodiment of Scarlet Devil* and its characters are (c) Team Shanghai Alice / ZUN.
This is an unofficial fan project, not affiliated with or endorsed by them, Texas Instruments, or the Ndless team.
Per-component breakdown: [licensing](docs/licensing.md).

## Acknowledgements

- [th06](https://github.com/happyhavoc/th06)
- [th06-sdl2](https://github.com/CNTianQi233/th06-sdl2)
- [Ndless](https://github.com/ndless-nspire/Ndless)
- [nKaruga](https://github.com/Exolete/nKaruga)
- [Fusion Pixel Font](https://github.com/TakWolf/fusion-pixel-font)
