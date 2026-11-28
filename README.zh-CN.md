# nth06

[![License: GPL-3.0](https://img.shields.io/badge/license-GPL--3.0-blue.svg?logo=gnu&logoColor=white)](LICENSE)
[![Platform: TI-Nspire + Ndless](https://img.shields.io/badge/platform-TI--Nspire%20%2B%20Ndless-blue.svg)](docs/building.md)
[![Status: v0.1](https://img.shields.io/badge/status-v0.1-orange.svg)](docs/status.md)

[English](README.md) | **简体中文**

*東方紅魔郷 ～ the Embodiment of Scarlet Devil*（TH06）在 TI-Nspire CX / CX CAS 上的非官方移植。

游戏逻辑来自逆向工程源码 [th06](https://github.com/happyhavoc/th06)，经
[th06-sdl2](https://github.com/CNTianQi233/th06-sdl2) 分支取得。平台层（显示、输入、计时、文件读写）与
在 132 MHz ARM9 上逐像素绘制的 320×240 软件光栅器均为从零重写。

<table width="100%" align="center">
  <tr>
    <td width="33%" align="center" valign="center"><img src="docs/img/title.png" alt="标题画面" width="100%"></td>
    <td width="33%" align="center" valign="center"><img src="docs/img/stage.png" alt="stage 画面" width="100%"></td>
    <td width="33%" align="center" valign="center"><img src="docs/img/menu.png" alt="主菜单" width="100%"></td>
  </tr>
  <tr>
    <td width="33%" align="center" valign="center"><sub>标题</sub></td>
    <td width="33%" align="center" valign="center"><sub>stage 1</sub></td>
    <td width="33%" align="center" valign="center"><sub>主菜单</sub></td>
  </tr>
</table>

## 当前状态

v0.1 可以启动、播放开场、进入标题画面、菜单与 stage 1。stage 内帧率为个位数，菜单则快得多。音频为空实现。
stage 2–6、Extra、Replay、存档均未实测，结算画面存在已知的堆损坏崩溃。完整清单见[状态说明](docs/status.md)。

## 文档

| 文档 | 内容 |
|---|---|
| [快速开始](docs/quickstart.md) | 装到计算器、准备游戏数据、按键 |
| [构建说明](docs/building.md) | Ndless SDK、工具链、宿主模拟器、资源与字表生成 |
| [架构说明](docs/architecture.md) | 平台层与光栅器内部实现 |
| [状态说明](docs/status.md) | 已实现 / 部分实现 / 未实现、已知问题、硬件限制 |
| [逐像素比对](docs/parity.md) | 与 640×480 PC 原版的像素差异 |
| [上游关系](docs/upstream.md) | 与 th06、th06-sdl2 的关系 |

## 目录结构

```text
src/        平台层、光栅器、游戏逻辑（104 个文件）
include/    游戏代码所需的极简 SDL2 兼容头
host/       宿主模拟器入口、计时与输入桩
tools/      build.py、build_sim.py、zehn.py、pbg3.py、prep_assets.py
tns/tools/  genfont.py，生成 12×12 UI 字表
docs/       上表列出的文档
release/    v0.1 二进制
```

## 许可

本仓库整体以 [GPL-3.0](LICENSE) 发布：平台层、光栅器、宿主模拟器、工具与文档均在此列。
`src/` 中的游戏逻辑改写自 [th06](https://github.com/happyhavoc/th06) 与
[th06-sdl2](https://github.com/CNTianQi233/th06-sdl2)，两者上游为 CC0-1.0、不作任何保留，
因此把这份混合代码按 GPL-3.0 发布是允许的；上游仍可按 CC0 使用。

该许可只覆盖代码。游戏数据档案、字体与音频**不**在仓库内分发，也不在本项目的授权范围内，需自备正版游戏。
v0.1 二进制内嵌一份由 Fusion Pixel Font 12px 生成的 12×12 点阵，仍受 OFL-1.1 约束
（`docs/third-party/OFL-fusion-pixel.txt`）。

*東方紅魔郷 ～ the Embodiment of Scarlet Devil* 及其角色版权属于上海アリス幻樂団 / ZUN。
本项目为非官方同人作品，与上海アリス幻樂団、ZUN、Texas Instruments、Ndless 团队无关联、未获其背书。
逐项划分见[许可说明](docs/licensing.md)。

## 致谢

- [th06](https://github.com/happyhavoc/th06)
- [th06-sdl2](https://github.com/CNTianQi233/th06-sdl2)
- [Ndless](https://github.com/ndless-nspire/Ndless)
- [nKaruga](https://github.com/Exolete/nKaruga)
- [Fusion Pixel Font](https://github.com/TakWolf/fusion-pixel-font)
