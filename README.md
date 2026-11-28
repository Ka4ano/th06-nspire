# nth06

[![License: CC0-1.0](https://img.shields.io/badge/license-CC0--1.0-lightgrey.svg)](LICENSE)
[![Platform: TI-Nspire + Ndless](https://img.shields.io/badge/platform-TI--Nspire%20%2B%20Ndless-blue.svg)](docs/building.md)
[![Status: v0.1](https://img.shields.io/badge/status-v0.1-orange.svg)](docs/status.md)

**English** | [简体中文](README.zh-CN.md)

An unofficial port of [*東方紅魔郷 ～ the Embodiment of Scarlet Devil*](https://en.touhouwiki.net/wiki/Embodiment_of_Scarlet_Devil) (TH06) to the TI-Nspire CX with [Ndless](https://github.com/ndless-nspire/Ndless). The platform layer and the 320×240 software rasterizer are written from scratch; the game logic is a port of the reverse-engineered [th06](https://github.com/happyhavoc/th06) source through [th06-sdl2](https://github.com/CNTianQi233/th06-sdl2).

<table width="100%" align="center">
  <tr>
    <td width="33%" align="center" valign="center"><strong>Title screen</strong></td>
    <td width="33%" align="center" valign="center"><strong>Stage play</strong></td>
    <td width="33%" align="center" valign="center"><strong>Main menu</strong></td>
  </tr>
  <tr>
    <td width="33%" align="center" valign="center"><img src="docs/img/title.png" alt="Title screen" width="100%"></td>
    <td width="33%" align="center" valign="center"><img src="docs/img/stage.png" alt="Stage play" width="100%"></td>
    <td width="33%" align="center" valign="center"><img src="docs/img/menu.png" alt="Main menu" width="100%"></td>
  </tr>
</table>

## Key features

- Runs the real game: stage scripts, enemy and danmaku logic, dialogue, demo playback, scoring, and the original `.std`/`.anm` data formats. Only stage 1 is exercised so far; replays and stages 2–6 are untested.
- Full 320×240 software rasterizer for a 132 MHz ARM9 with no GPU: bilinear-free point sampling, affine spans, colour-key cutouts, additive and 50 % blending, per-texture tint tables, and a depth buffer that can be switched off when its cost is not worth it.
- GBK text pipeline: the Chinese fan-translated assets render through a generated 12×12 bitmap font and a GBK → Unicode table.
- Stage fog, the HUD score panel, and the right-hand 319th column are patched to match the 640×480 PC original (see [parity notes](docs/parity.md)).
- Two targets from one source tree: the calculator binary, and a **host simulator** that renders the same 320×240 frames to PPM for pixel comparison. (Binary output is not byte-reproducible — a `__DATE__`/`__TIME__` build stamp is logged at boot.)
- **Does not include** audio: BGM and sound effects are stubbed out.
- **Does not include** any game data. You supply the data from your own copy.

## Software and Hardware Support

### Supported handhelds

Any TI-Nspire model that supports Ndless and has a 320×240 colour screen:

- TI-Nspire CX / CX CAS — the configuration this port is developed and tested on
- TI-Nspire CM-C / CM-C CAS — same hardware class, expected to work
- TI-Nspire CX II — not tested; requires an Ndless build with Zehn support for that OS

### OS and Ndless versions

| OS | Ndless | Runtime |
|:--:|:------:|:-------:|
| 4.4.0 | Ndless r2023 — the tested pair | Modern Zehn |
| any OS Ndless supports | Ndless r2004 or newer | Modern Zehn |

The binary asks for `--ndless-rev-min 2004` and the `240x320-support` flag, so any Zehn-capable Ndless from r2004 upward can load it. OS 4.4.0 + Ndless r2023 is what every screenshot in this repository was taken with.

## Quickstart

### Download

From the latest release, download `ntouhou.tns`. Nothing else is needed on the calculator side.

### Prepare the game data

`nth06` reads the original game archives — it does not ship them. Own a copy of the game, then:

```bash
python tools/prep_assets.py /path/to/th06 /path/to/prepped
```

`prep_assets.py` rewrites the five `.DAT` archives (`th06c_CM`, `_IN`, `_TL`, `_ST`, `_ED`) for the calculator: images at least 640×480 are box-filtered down to half size and stored as raw RGB565, everything else is passed through untouched. The result is a set of `.DAT.tns` files.

Put the launcher and the archives in the same directory on the calculator:

```text
ntouhou.tns
th06c_CM.DAT.tns
th06c_IN.DAT.tns
th06c_ST.DAT.tns
th06c_TL.DAT.tns
th06c_ED.DAT.tns
```

### Generate the UI font (optional)

The pause dialog uses a 12×12 bitmap font that is **not** in this repository (fonts are copyrighted, and a bitmap derived from one is a derivative work). Without it the dialog still opens, just without the key hints. To build a font from a font file you are allowed to use:

```bash
python tns/tools/genfont.py --font /path/to/font.ttf
```

A pixel font designed at 12 px (Fusion Pixel, Zpix, Unifont) looks far better than an outline font at this size. Details in [building](docs/building.md).

### Transfer to the handheld

Copy the files over with TI-Nspire Computer Link or any mass-storage method, then launch `ntouhou.tns` from the Ndless file browser.

## Controls

| Keys | Action |
|---|---|
| `8` `2` `4` `6` / arrow pad | Move |
| `Z` or `5` | Shoot / confirm |
| `X` | Bomb |
| `Shift` | Focus (slow movement) |
| `Enter` | Confirm |
| `Esc` / `Menu` | Pause menu |
| `Ctrl` | Skip dialogue |
| `On` (scratchpad) or `Esc`+`Enter` | Force quit |

## Building from source

The calculator build needs an Ndless SDK and an `arm-none-eabi` toolchain; the host simulator needs any C++20 compiler:

```bash
python tools/build.py --sdk /path/to/ndless-sdk --out release/ntouhou.tns
python tools/build_sim.py --out .build/sim.exe
```

See the [building guide](docs/building.md) for the SDK layout, toolchain download, `low` (160×120) variant, and simulator environment variables.

## Known limitations

- **In-stage frame rate is single-digit FPS** (title screen and menus are much faster). Every pixel is drawn by the CPU; a 132 MHz ARM9 with no GPU and no FPU does not have the headroom. The v0.1 release is honest about this rather than optimised for it.
- No audio at all.
- The 12×12 font is legible but coarse; Chinese strokes are at the limit of a 320×240 screen.
- Three HUD details still differ from the PC original: the score panel's patterned background shows through, the stage-logo watermark is brighter, and the `Power`/`Graze` labels are brighter. See [docs/parity.md](docs/parity.md).
- The stage background's colour-key region is uploaded opaque; nothing currently samples it, so no visible artefact, but it is unimplemented.
- A heap corruption (`0xC0000374`, Windows host) still reproduces on some result-screen paths in the simulator.
- Settings are not persisted between runs.

## Project layout

```text
src/            platform layer, rasterizer, game logic (104 files)
include/        minimal SDL2-compatible headers the game code includes
host/           host simulator entry point and timing/input shims
tools/          build.py, build_sim.py, zehn.py, pbg3.py, prep_assets.py
tns/tools/      genfont.py — generates the 12x12 UI font blob
docs/           building, architecture, status, parity
release/        the v0.1 binary (ntouhou.tns)
```

## Fork or standalone?

Standalone. `src/` shares 83 files with the upstream tree and 81 of them are modified; 40 files — the platform layer, the rasterizer and the asset hooks — have no upstream counterpart. v0.1 is published as its own repository rather than as a fork, because there is no reasonable patch series to review. If the rasterizer is ever upstreamed, it fits as a fourth `GfxInterface` backend.

## License & Disclaimer

[CC0-1.0](LICENSE) — same as the `th06` reverse-engineering lineage.

This repository contains no game code or data owned by Team Shanghai Alice, no game archives, no fonts, and no audio. You must own the game to use this.

The port is a from-scratch platform layer over a decompilation; it has been tested end to end on real hardware but not audited line by line. Expect rough edges, and see [status](docs/status.md) for the current ones.

## Acknowledgements

- [th06](https://github.com/happyhavoc/th06) — the reverse-engineered source this port derives from
- [th06-sdl2](https://github.com/CNTianQi233/th06-sdl2) — the SDL2 branch that provided the game-side tree (CC0, archived)
- [Ndless](https://github.com/ndless-nspire/Ndless) — the TI-Nspire native-code loader and SDK
- [nKaruga](https://github.com/Exolete/nKaruga) — an earlier Nspire game that showed what the hardware tolerates
- [GB2312](https://en.wikipedia.org/wiki/GB_2312) code tables and the fan translation that produced the Chinese assets
- [Fusion Pixel Font](https://github.com/TakWolf/fusion-pixel-font) — the 12 px pixel font used to generate the bitmap embedded in the v0.1 binary (OFL-1.1)
- *And*, the game itself: **[東方紅魔郷 ～ the Embodiment of Scarlet Devil](https://en.touhouwiki.net/wiki/Embodiment_of_Scarlet_Devil)**, © Team Shanghai Alice / ZUN
