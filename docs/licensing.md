# 许可与权利划分

本仓库整体以 **GPL-3.0**（GNU General Public License v3.0）发布，全文见根目录 [LICENSE](../LICENSE)。
仓库**只包含代码与文档**：游戏本体（数据、图像、音乐、文字）、字体与音频都不在仓库内，也不在本项目的授权范围内。

## 逐项说明

| 内容 | 位置 | 许可状态 |
|---|---|---|
| 平台层（显示、输入、计时、文件读写） | `src/platform/`、`include/` | 本项目原创，GPL-3.0 |
| 320×240 软件光栅器 | `src/graphics/NspireGfx.*`、`src/graphics/GfxInterface.hpp` | 本项目原创，GPL-3.0 |
| 宿主模拟器 | `host/` | 本项目原创，GPL-3.0 |
| 构建与资源工具 | `tools/`、`tns/tools/` | 本项目原创，GPL-3.0 |
| 文档 | `README*.md`、`docs/` | 本项目原创，GPL-3.0 |
| 游戏逻辑（其余 `src/` 文件） | `src/` | 改写自 th06 / th06-sdl2；上游为 CC0-1.0，可自由再许可，本仓库按 GPL-3.0 发布 |
| Shift-JIS / GBK 码表 | `src/thirdparty/` | 见「第三方代码」 |
| 游戏数据档案 | 不在仓库内 | 不属于本项目，需自备正版游戏；不得再分发 |
| 字体 | 不在仓库内 | 字体有版权，点阵是衍生作品；需自备有权使用的字体自行生成 |
| 音频 | 不在仓库内 | BGM / 音效在移植中为空实现，无音频资源 |
| v0.1 二进制内嵌的字模 | `release/ntouhou.tns` | Fusion Pixel Font 12px，**OFL-1.1**，全文 `docs/third-party/OFL-fusion-pixel.txt` |

## GPL-3.0 的含义

你可以自由使用、修改、再分发本项目。分发修改过的版本（或基于它的二进制）时，需要按 GPL-3.0
提供完整的对应源码、保留版权与许可声明，并以同一许可发布衍生作品。

`src/` 的游戏逻辑改写自 CC0-1.0 的上游（[th06](https://github.com/happyhavoc/th06) →
[th06-sdl2](https://github.com/CNTianQi233/th06-sdl2)，出处见[上游关系](upstream.md)）。
CC0 不作任何权利保留，因此把这份混合代码整体按 GPL-3.0 发布是允许的；上游本身仍可按 CC0 使用。

## 第三方代码

`src/thirdparty/sjis_conv_table.h` 是 Shift-JIS → Unicode 的查表数据，出自 Stack Overflow 上
<https://stackoverflow.com/questions/33165171/> 的转换表，按原样随代码附带。

`include/` 下是为了脱离 SDL2 而手写的兼容头，只声明本移植实际用到的符号，不包含 SDL2 的实现。

## 字体

`release/ntouhou.tns` 内嵌的 12×12 点阵由 **Fusion Pixel Font 12px** 生成。字体本身与由它导出的点阵
仍受 **SIL Open Font License 1.1** 约束（不因嵌入二进制而改为 GPL），OFL 全文见
[`docs/third-party/OFL-fusion-pixel.txt`](third-party/OFL-fusion-pixel.txt)，字体工程见
<https://github.com/TakWolf/fusion-pixel-font>。仓库不分发字体文件本身；自行构建时用
`tns/tools/genfont.py` 与你自己有权使用的字体生成。

## 商标与免责

*東方紅魔郷 ～ the Embodiment of Scarlet Devil* 及其角色、名称属于上海アリス幻樂団 / ZUN。
本移植是非官方个人作品，与上海アリス幻樂団、ZUN、Texas Instruments、Ndless 团队均无关联，
也未获得其授权或背书。

使用本项目需要你自行合法持有游戏本体。仓库内不提供、也不应传播任何游戏资源。
