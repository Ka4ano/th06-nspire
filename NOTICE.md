# NOTICE — 来源、许可与版权

## 本仓库的代码

以 **GPL-3.0**（GNU General Public License v3.0）发布，全文见 [LICENSE](LICENSE)。
你可以自由使用、修改、再分发；分发修改版或二进制时，需按同一许可提供对应源码。

`src/` 的游戏逻辑改写自 CC0-1.0 的上游（见下表）；CC0 不作任何保留，
因此把整个代码库按 GPL-3.0 发布是允许的。

## 上游

| 项目 | 许可 | 与本仓库的关系 |
|---|---|---|
| [CNTianQi233/th06-sdl2](https://github.com/CNTianQi233/th06-sdl2) | CC0 1.0 | 本移植的直接起点（现已归档）。`src/` 里大部分文件源自它 |
| [happyhavoc/th06](https://github.com/happyhavoc/th06) | 见其仓库 | 東方紅魔郷 v1.02h 的社区反编译工程，th06-sdl2 建立在其上 |
| [Ndless](https://github.com/ndless-nspire/Ndless) | 见其仓库 | 计算器上的运行时/链接目标。本仓库**不包含** Ndless 的代码或 SDK |

`src/graphics/GfxInterface.hpp` 里 `GfxInterface` 抽象层的设计、以及
`AnmManager`/`Stage`/`GameWindow` 的原始结构均来自上游；本移植对其做了 ARMv5 适配，
具体差异见 [docs/architecture.md](docs/architecture.md)。

## 游戏内容（不在本仓库）

東方紅魔郷 ～ the Embodiment of Scarlet Devil 的**全部美术、音乐、脚本、文本**
版权归 **上海アリス幻樂団 / ZUN** 所有。

本仓库**不包含也不分发**任何游戏资源。运行所需的 `.DAT` 档案必须由使用者从
自己合法拥有的游戏副本中提取（见 [docs/building.md](docs/building.md) 第 3 节）。
请勿上传、镜像或以任何形式分发这些档案。

如果你要发布预编译的 `.tns`，请只发布程序本体；资源档案让使用者自行准备。

## 字体（不在本仓库）

对话框需要一个 12×12 点阵字表。字表**不随仓库分发**：字体受版权保护，由它导出的点阵
属于衍生作品，我们没有权利替使用者挑选字体并再分发。

`tns/tools/genfont.py` 是官方生成入口，用**你自己有权使用**的字体生成：

```bash
python tns/tools/genfont.py --font /path/to/font.ttf
```

产物写在 `tns/v24_font/font_data.h`，已被 `.gitignore` 排除。没有这个文件时
`src/platform/nsp_ui.cpp` 走内置空字表：暂停对话框仍会画出边框和遮罩，但不显示文字，
构建不会失败。专为 12 px 设计的像素字体效果最好。

`release/ntouhou.tns` 是唯一例外：为了让发布版开箱可用，该二进制内嵌了一份由
**Fusion Pixel Font 12px**（TakWolf，OFL-1.1）生成的 12×12 点阵。没有修改字形设计，
只做了 12 px 的整像素取样。OFL 全文见 [`docs/third-party/OFL-fusion-pixel.txt`](docs/third-party/OFL-fusion-pixel.txt)，
字体工程见 <https://github.com/TakWolf/fusion-pixel-font>。

## 第三方代码

`src/thirdparty/` 下是 Shift-JIS / GBK 码表转换，其中 `sjis_conv_table.h` 的转换表出自
<https://stackoverflow.com/questions/33165171/>，按原样附带；其余来自上游。`include/` 下是
为了脱离 SDL2 而手写的兼容头，只声明本移植实际用到的符号，不包含 SDL2 的实现。

## 商标

“Touhou Project”“東方Project”等名称与相关角色属于其权利人。本项目为非官方的
个人移植作品，与 ZUN、上海アリス幻樂団、Texas Instruments、Ndless 团队均无关联。
