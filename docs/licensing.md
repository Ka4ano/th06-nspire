# 许可与权利划分

本仓库**只包含代码与文档**。游戏本体（数据、图像、音乐、文字）、字体与音频都不在仓库内，
也不在 CC0 的授权范围内。

## 逐项说明

| 内容 | 位置 | 许可状态 |
|---|---|---|
| 平台层（显示、输入、计时、文件读写） | `src/platform/`、`include/` | 本项目原创，CC0-1.0 |
| 320×240 软件光栅器 | `src/graphics/NspireGfx.*`、`src/graphics/GfxInterface.hpp` | 本项目原创，CC0-1.0 |
| 宿主模拟器 | `host/` | 本项目原创，CC0-1.0 |
| 构建与资源工具 | `tools/`、`tns/tools/` | 本项目原创，CC0-1.0 |
| 文档 | `README*.md`、`docs/` | 本项目原创，CC0-1.0 |
| 游戏逻辑（其余 `src/` 文件） | `src/` | 派生自 th06 / th06-sdl2，上游同为 CC0-1.0；修改部分同样以 CC0-1.0 发布 |
| Shift-JIS / GBK 码表 | `src/thirdparty/` | 来自上游，随上游许可（CC0-1.0） |
| 游戏数据档案 | 不在仓库内 | 不属于本项目，需自备正版游戏；不得再分发 |
| 字体 | 不在仓库内 | 字体有版权，点阵是衍生作品；需自备有权使用的字体自行生成 |
| 音频 | 不在仓库内 | BGM / 音效在移植中为空实现，无音频资源 |
| v0.1 二进制内嵌的字模 | `release/ntouhou.tns` | 由 Fusion Pixel Font 12px（OFL-1.1）生成，全文见 `docs/third-party/OFL-fusion-pixel.txt` |

## 许可文本

仓库根目录的 [LICENSE](../LICENSE) 是 CC0 1.0 Universal 全文。CC0 放弃著作权并要求不作任何担保；
对本仓库中的原创代码与文档，即表示你可以任意使用、修改、再分发，无需署名。

`src/` 中派生自上游的部分沿用上游的 CC0-1.0；上游出处见[上游关系](upstream.md)。

## 商标与免责

*東方紅魔郷 ～ the Embodiment of Scarlet Devil* 及其角色、名称属于上海アリス幻樂団 / ZUN。
本移植是非官方个人作品，与上海アリス幻樂団、ZUN、Texas Instruments、Ndless 团队均无关联，
也未获得其授权或背书。

使用本项目需要你自行合法持有游戏本体。仓库内不提供、也不应传播任何游戏资源。
