# nth06

[![License: CC0-1.0](https://img.shields.io/badge/license-CC0--1.0-lightgrey.svg)](LICENSE)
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

[CC0-1.0](LICENSE), the same as the th06 lineage. No game data, fonts, or audio are included; you need your own
copy of the game. *東方紅魔郷* and its characters belong to Team Shanghai Alice / ZUN.

## Acknowledgements

- [th06](https://github.com/happyhavoc/th06) — the reverse-engineered source
- [th06-sdl2](https://github.com/CNTianQi233/th06-sdl2) — the SDL2 branch that provided the game-side tree (CC0, archived)
- [Ndless](https://github.com/ndless-nspire/Ndless) — the TI-Nspire native-code loader and SDK
- [nKaruga](https://github.com/Exolete/nKaruga) — an earlier Nspire game that showed what the hardware tolerates
- [Fusion Pixel Font](https://github.com/TakWolf/fusion-pixel-font) — the 12 px font used for the bitmap in the v0.1 binary (OFL-1.1)
