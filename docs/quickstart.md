# 快速开始

## 1. 准备计算器

需要能跑 Ndless 的 TI-Nspire（320×240 彩色屏）。实测组合是 OS 4.4.0 + Ndless r2023；
其他 Ndless 支持的 OS 只要 Ndless 版本 ≥ r2004 即可（二进制的 `ndless-rev-min` 为 2004）。

先装 Ndless，确认可以运行 `.tns` 原生程序。

## 2. 取二进制

从 [Releases](https://github.com/Ka4ano/th06-nspire/releases) 下载 `ntouhou.tns`。仓库里
`release/ntouhou.tns` 是同一份文件，校验值见 `release/SHA256SUMS.txt`。

## 3. 从自己的游戏数据生成资源档案

仓库不提供游戏数据，也不应传播。用自己合法拥有的 TH06 数据运行：

```bash
python tools/prep_assets.py game/original game/prepped
```

输入是原版的五个档案 `th06c_CM.DAT`、`th06c_IN.DAT`、`th06c_TL.DAT`、`th06c_ST.DAT`、
`th06c_ED.DAT`（放在 `game/original/`），输出是同名的 `.DAT.tns`。脚本会把不小于
640×480 的图减半成 320×240 裸 RGB565，其余条目原样透传。细节见[构建说明](building.md)第 3 节。

## 4. 拷贝到计算器

把以下六个文件放进计算器**同一个文件夹**：

```text
ntouhou.tns
th06c_CM.DAT.tns
th06c_IN.DAT.tns
th06c_ST.DAT.tns
th06c_TL.DAT.tns
th06c_ED.DAT.tns
```

用 TI-Nspire Computer Link 或任何 U 盘方式传输，然后在 Ndless 的文件浏览器里运行 `ntouhou.tns`。

## 5. 按键

| 按键 | 作用 |
|---|---|
| `8` `2` `4` `6` / 方向键 | 移动 |
| `Z` 或 `5` | 射击 / 确认 |
| `X` | Bomb |
| `Shift` | 低速（Focus） |
| `Enter` | 确认 |
| `Esc` / `Menu` | 暂停菜单 |
| `Ctrl` | 跳过对话 |
| 主屏键（Scratchpad）单按，或 `Esc`+`Enter` 同按 | 强制退出 |

## 性能（v0.1 实测水平）

| 场景 | 帧率 |
|---|---|
| 标题 / 主菜单 / 选人 | 数十 fps |
| stage 内 | 个位数 fps |

全部像素由 CPU 逐点绘制，132 MHz ARM926EJ-S 没有 GPU、没有 FPU，弹幕一多就只有个位数帧率。
这是 v0.1 的真实水平，后续版本会继续压渲染开销。

## 界面字表

暂停对话框使用 12×12 点阵字，字表不随仓库分发（字体有版权，点阵是衍生作品）。
发布版二进制已内嵌一份由 Fusion Pixel Font 12px（OFL-1.1）生成的字表，开箱即可显示中文；
自行构建时若想显示中文，需用 `tns/tools/genfont.py` 从你有权使用的字体生成，见
[构建说明](building.md)第 4 节。没有字表时暂停框仍会打开，只是不显示文字。
