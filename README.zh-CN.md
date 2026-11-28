# nth06

[![License: CC0-1.0](https://img.shields.io/badge/license-CC0--1.0-lightgrey.svg)](LICENSE)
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

[CC0-1.0](LICENSE)，与 th06 一脉相同。仓库不含游戏数据、字体与音频，需自备游戏本体。
*東方紅魔郷* 及其角色版权属于上海アリス幻樂団 / ZUN。

## 致谢

- [th06](https://github.com/happyhavoc/th06) —— 逆向工程源码
- [th06-sdl2](https://github.com/CNTianQi233/th06-sdl2) —— 提供游戏侧代码树的 SDL2 分支（CC0，已归档）
- [Ndless](https://github.com/ndless-nspire/Ndless) —— TI-Nspire 原生代码加载器与 SDK
- [nKaruga](https://github.com/Exolete/nKaruga) —— 早期 Nspire 游戏，验证了硬件承受力
- [Fusion Pixel Font](https://github.com/TakWolf/fusion-pixel-font) —— v0.1 二进制内嵌点阵所用 12 px 字体（OFL-1.1）
