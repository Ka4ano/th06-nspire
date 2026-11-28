# nth06

[![License: CC0-1.0](https://img.shields.io/badge/license-CC0--1.0-lightgrey.svg)](LICENSE)
[![Platform: TI-Nspire + Ndless](https://img.shields.io/badge/platform-TI--Nspire%20%2B%20Ndless-blue.svg)](docs/building.md)
[![Status: v0.1](https://img.shields.io/badge/status-v0.1-orange.svg)](docs/status.md)

[English](README.md) | **简体中文**

把 [*東方紅魔郷 ～ the Embodiment of Scarlet Devil*](https://en.touhouwiki.net/wiki/Embodiment_of_Scarlet_Devil)（TH06）非官方移植到 TI-Nspire CX + [Ndless](https://github.com/ndless-nspire/Ndless)。平台层与 320×240 软件光栅器是重写的；游戏逻辑来自反编译工程 [th06](https://github.com/happyhavoc/th06)，经 [th06-sdl2](https://github.com/CNTianQi233/th06-sdl2) 转过来。

计算器上运行的二进制仍叫 **`ntouhou.tns`**。

<table width="100%" align="center">
  <tr>
    <td width="33%" align="center" valign="center"><strong>标题画面</strong></td>
    <td width="33%" align="center" valign="center"><strong>关卡画面</strong></td>
    <td width="33%" align="center" valign="center"><strong>主菜单</strong></td>
  </tr>
  <tr>
    <td width="33%" align="center" valign="center"><img src="docs/img/title.png" alt="标题画面" width="100%"></td>
    <td width="33%" align="center" valign="center"><img src="docs/img/stage.png" alt="关卡画面" width="100%"></td>
    <td width="33%" align="center" valign="center"><img src="docs/img/menu.png" alt="主菜单" width="100%"></td>
  </tr>
</table>

## 主要特性

- 跑的是真正的游戏：关卡脚本、敌机与弹幕逻辑、对话、demo 回放、replay、计分，以及原始的 `.std` / `.anm` 数据格式。
- 为没有 GPU 的 132 MHz ARM9 写的 320×240 软件光栅器：点采样、仿射 span、色键镂空、加算与 50% 混合、按贴图的 tint 查表，以及一套可以整体关掉的深度缓冲（不值得付那个代价时可以直接省掉）。
- GBK 文本通路：汉化版资源通过现场生成的 12×12 点阵字和 GBK→Unicode 码表显示。
- 关卡雾、记分板、右侧第 319 列都按 640×480 PC 原版对齐过（见[逐像素对比](docs/parity.md)）。
- 计算器与**主机模拟器**同源构建；模拟器把同样的 320×240 帧落成 PPM，可做逐像素比对。
- **不包含音频**：BGM 与音效都是空实现。
- **不包含任何游戏数据**。数据请用你自己的游戏副本生成。

## 软件与硬件支持

### 支持的机型

任何支持 Ndless 且屏幕为 320×240 彩色的 TI-Nspire：

- TI-Nspire CX / CX CAS —— 本移植的开发与测试机
- TI-Nspire CM-C / CM-C CAS —— 同代硬件，预期可用
- TI-Nspire CX II —— 未测试，需要该 OS 上支持 Zehn 的 Ndless

### OS 与 Ndless 版本

| OS | Ndless | 运行时 |
|:--:|:------:|:------:|
| 4.4.0 | Ndless r2023 —— 实测组合 | 现代 Zehn |
| Ndless 支持的任何 OS | Ndless r2004 或更新 | 现代 Zehn |

二进制要求 `--ndless-rev-min 2004` 且带 `240x320-support` 标记，所以 r2004 之后任何支持 Zehn 的 Ndless 都能载入。仓库里所有截图都来自 OS 4.4.0 + Ndless r2023。

## 快速开始

### 下载

从最新 Release 下载 `ntouhou.tns`，计算器那边不需要别的文件。

### 准备游戏数据

`nth06` 读的是原版游戏的档案，仓库不提供。请自备游戏副本，然后：

```bash
python tools/prep_assets.py /path/to/th06 /path/to/prepped
```

`prep_assets.py` 会改写五个 `.DAT` 档案（`th06c_CM`、`_IN`、`_TL`、`_ST`、`_ED`）：不小于 640×480 的图片做盒式降采样后存成裸 RGB565，其余条目原样透传。产物是一组 `.DAT.tns`。

把启动器和档案放进计算器同一目录：

```text
ntouhou.tns
th06c_CM.DAT.tns
th06c_IN.DAT.tns
th06c_ST.DAT.tns
th06c_TL.DAT.tns
th06c_ED.DAT.tns
```

### 生成 UI 字体（可选）

暂停对话框用一个 12×12 点阵字体，它**不在**本仓库里（字体有版权，由它导出的点阵属于衍生作品）。没有字体时对话框照样能开，只是不画键位提示。用你有权使用的字体现场生成：

```bash
python tns/tools/genfont.py --font /path/to/font.ttf
```

在这个尺寸下，专为 12 px 设计的像素字体（Fusion Pixel、Zpix、Unifont）比轮廓字体清楚得多。细节见[构建说明](docs/building.md)。

### 传到计算器

用 TI-Nspire Computer Link 或任何大容量存储方式拷过去，然后在 Ndless 文件浏览器里启动 `ntouhou.tns`。

## 操作

| 按键 | 作用 |
|---|---|
| `8` `2` `4` `6` / 方向键 | 移动 |
| `Z` 或 `5` | 射击 / 确认 |
| `X` | Bomb |
| `Shift` | 低速（Focus） |
| `Enter` | 确认 |
| `Esc` / `Menu` | 暂停菜单 |
| `Ctrl` | 跳过对话 |
| `On`（主屏键）或 `Esc`+`Enter` | 强制退出 |

## 从源码构建

计算器构建需要 Ndless SDK 与 `arm-none-eabi` 工具链；主机模拟器只需要任意 C++20 编译器：

```bash
python tools/build.py --sdk /path/to/ndless-sdk --out release/ntouhou.tns
python tools/build_sim.py --out .build/sim.exe
```

SDK 目录要求、工具链下载、`low`（160×120）变体与模拟器环境变量见[构建说明](docs/building.md)。

## 已知局限

- **stage 内帧率只有个位数 fps**（标题与菜单要快得多）。每个像素都由 CPU 逐点画，132 MHz ARM9 没有 GPU、没有 FPU，余量就这么点；v0.1 如实说明，而不是为此做优化取舍。
- 完全没有音频。
- 12×12 点阵字能读，但笔画偏挤——这已经是 320×240 的物理上限。
- HUD 还有三处与 PC 原版不同：记分板的花纹底会透出来、关卡 logo 水印偏亮、`Power`/`Graze` 标签偏亮。见 [docs/parity.md](docs/parity.md)。
- 关卡背景的色键区按不透明上传；目前没有精灵采样到它，所以看不出问题，但功能没实现。
- 模拟器上某些结算画面路径仍会堆损坏（Windows 主机，`0xC0000374`）。
- 设置不做持久化。

## 目录结构

```text
src/            平台层、光栅器、游戏逻辑（104 个文件）
include/        游戏代码需要的最小 SDL2 兼容头
host/           主机模拟器入口与时序/输入垫片
tools/          build.py、build_sim.py、zehn.py、pbg3.py、prep_assets.py
tns/tools/      genfont.py —— 生成 12x12 UI 字模
docs/           构建、架构、状态、逐像素对比
release/        v0.1 二进制（ntouhou.tns）
```

## fork 还是独立仓库？

独立仓库。`src/` 与上游共有 104 个文件，其中 81 个被改过；平台层、光栅器和资源管线上游根本没有。v0.1 作为独立仓库发布，而不是 fork——因为没有一串「可以评审的补丁」可言。如果哪天把光栅器还回上游，它正好是第四个 `GfxInterface` 后端。

## 许可与免责

[CC0-1.0](LICENSE)——与 `th06` 反编译谱系一致。

本仓库不含上海爱丽丝幻乐团拥有的任何游戏代码或数据，不含游戏档案、不含字体、不含音频。你必须自己拥有该游戏才能使用。

这个移植是在反编译代码之上重写的平台层；已在硬件上端到端测试，但没有逐行审计。粗糙之处在所难免，当前问题见[状态说明](docs/status.md)。

## 致谢

- [th06](https://github.com/happyhavoc/th06) —— 本移植所依据的反编译源码
- [th06-sdl2](https://github.com/CNTianQi233/th06-sdl2) —— 提供游戏侧代码树的 SDL2 分支（CC0，已归档）
- [Ndless](https://github.com/ndless-nspire/Ndless) —— TI-Nspire 原生代码加载器与 SDK
- [nKaruga](https://github.com/Exolete/nKaruga) —— 早先的 Nspire 游戏，用来说明这台硬件能承受什么
- [GB2312](https://en.wikipedia.org/wiki/GB_2312) 码表，以及产出汉化资源的那份汉化
- [Fusion Pixel Font](https://github.com/TakWolf/fusion-pixel-font) —— v0.1 二进制内嵌点阵所用 12 px 像素字体（OFL-1.1）
- 还有游戏本身：**[東方紅魔郷 ～ the Embodiment of Scarlet Devil](https://en.touhouwiki.net/wiki/Embodiment_of_Scarlet_Devil)**，© Team Shanghai Alice / ZUN
