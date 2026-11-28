# 构建与运行

本移植的构建分四块，互相独立：

| 要做什么 | 需要什么 |
|---|---|
| 编 `ntouhou.tns`（上机用） | Ndless SDK + `arm-none-eabi-gcc` + Python 3 |
| 编 `sim`（宿主机跑，用于看画面/调渲染） | 任意 C++20 编译器 + Python 3 |
| 准备资源档案 | Python 3 + Pillow + 你合法拥有的 TH06 数据 |
| 生成 UI 字表（可选） | Python 3 + Pillow + 你有权使用的字体 |

两个脚本都只依赖标准库；`tools/build.py` 在 Windows / macOS / Linux 上都能跑
（它自己处理 `.exe` 后缀和工具链目录），不需要 bash。

---

## 1. 设备版：`python tools/build.py`

### 1.1 拿 Ndless SDK

```sh
git clone --recursive https://github.com/ndless-nspire/Ndless
cd Ndless/ndless-sdk
./build_tools.sh          # 或用官方文档里的流程；需要同一套 arm-none-eabi 工具链
```

构建完之后，脚本只用到 SDK 的这几样东西：

```
<ndless-sdk>/system/ldscript       链接脚本
<ndless-sdk>/system/crt0.o         启动代码
<ndless-sdk>/system/crti.o
<ndless-sdk>/system/crtn.o
<ndless-sdk>/lib/libndls.a         Ndless 系统调用
<ndless-sdk>/lib/libsyscalls.a
<ndless-sdk>/lib/libnspireio.a
<ndless-sdk>/tools/zehn_loader/zehn_loader.tns   492 字节的加载器
<ndless-sdk>/include/              头文件（含 freetype2/）
```

`--sdk` 指到 `ndless-sdk` 目录即可；也可以设 `NDLESS_SDK` 环境变量，脚本还会
自动尝试 `../ndless-sdk` 和 `./ndless-sdk`。

### 1.2 拿交叉编译器

只要 `arm-none-eabi-gcc` / `arm-none-eabi-ld`（GCC 14 系验证过）：

* Windows：[xPack arm-none-eabi-gcc 14.2.1-1.1](https://github.com/xpack-dev-tools/arm-none-eabi-gcc-xpack/releases)
  解压后把 `…/bin` 传给 `--toolchain`，或整个目录放进 `toolchain/`（脚本会自动发现）。
* macOS / Linux：[Arm GNU Toolchain](https://developer.arm.com/downloads/-/arm-gnu-toolchain-downloads)
  或发行版包管理器，装完通常已在 PATH 上，无需 `--toolchain`。

### 1.3 编

```sh
python tools/build.py --out release/ntouhou.tns \
    --sdk ../Ndless/ndless-sdk \
    --toolchain ../toolchain/arm-gnu-toolchain-14.2.1-win32-x64/bin
```

输出形如：

```
sdk        …/ndless-sdk
toolchain  …/arm-gnu-toolchain-14.2.1-win32-x64/bin
compiling  47 sources
compiled   15.6s
linking
elf        2808660 bytes
tns        …/release/ntouhou.tns (1707772 bytes = 492 loader + 1707280 zehn)
```

常用选项：

| 选项 | 作用 |
|---|---|
| `--exclude <basename…>` | 跳过某些源文件（例如临时排除 `nsp_ui.cpp`） |
| `--define X=Y` | 追加编译宏，晚于默认值，因此可覆盖 `GAME_WINDOW_WIDTH_REAL` 等 |
| `--cflag "…"` | 追加任意编译参数 |
| `--clean` | 清掉对象缓存 |
| `--keep-elf` | 顺便把 ELF 拷出来（调试/反汇编用） |
| `--jobs N` | 并行度 |

### 1.4 低分辨率变体

原项目有一个 160×120 的 `low` 目标：

```sh
python tools/build.py --out /tmp/ntouhou_low.tns \
    --define GAME_WINDOW_WIDTH_REAL=160 --define GAME_WINDOW_HEIGHT_REAL=120
```

### 1.5 为什么不用 SDK 自带的 `genzehn`

Ndless 的 `genzehn` 在 macOS 上是个 Mach-O 二进制，在 Windows 上又是 shell 脚本
包装，对这个仓库都不好用。`tools/zehn.py` 是它的 Python 重实现：对同一个 ELF
产出的 zehn 段与官方工具**逐字节相同**（验证记录在 `tools/zehn.py` 顶部注释里），
最终 `.tns` = `zehn_loader.tns`(492 B) + zehn。

---

## 2. 模拟器：`python tools/build_sim.py`

它编译**同一份** `src/`，只是把平台层换成 `host/host_platform.cpp`：chrono 计时、
PPM 出帧、脚本化按键。渲染器（`graphics/NspireGfx.cpp`）和设备版是同一份代码，
所以在这里截到的画面就是计算器上会显示的画面。

```sh
python tools/build_sim.py --out sim            # 默认 g++/clang++（$CXX 可覆盖）
./sim
```

Windows 上脚本默认加 `-static`（MinGW 运行库不必随附）；其他平台不加，
可用 `--static` / `--no-static` 强制。

### 2.1 运行环境

模拟器读当前目录下的 `th06c_*.DAT.tns`，出图也写在当前目录，所以建议单独开一个
运行目录：

```sh
mkdir -p run && cd run
cp ../prep/th06c_*.DAT.tns .
cp ../sim .
```

| 变量 | 含义 |
|---|---|
| `SIM_FRAMES=N` | 跑到第 N 个呈现帧就退出（脚本化跑图必备） |
| `SIM_DUMP=<dir>` | 每若干帧落一张 320×240 PPM；**目录必须已存在** |
| `NSP_DUMP_EVERY=N` | 上面的“若干帧” |
| `NSP_DUMP_FRAMES=a,b,c` | 或者只落指定帧 |
| `NSP_INPUT="…"` | 脚本化输入，见下 |
| `NSP_FIXED_CLOCK=1` | 固定 step 计时，保证同一输入序列每次出同一帧 |
| `NSP_FREEZE_CLOCK=1` | 时钟完全冻结（逐帧调试用） |
| `NSP_DEBUG_FROM/TO` | 只在这些帧输出渲染调试日志 |
| `NSP_DRAW_DEBUG=1` | 打开逐 draw-call 统计 |

输入串的格式是 `起始-结束:按键;…`，帧号按**已呈现帧**计，按键名与
`platform/nsp_platform.h` 的 `NSP_IN_*` 一致：

```sh
NSP_INPUT='90-92:SHOOT;150-152:SHOOT;700-702:ENTER;760-762:SHOOT'
```

可用键：`UP DOWN LEFT RIGHT SHOOT BOMB FOCUS MENU SKIP ENTER PAUSE QUIT`。

一个常用组合（自动进 stage 并跑到第一波弹幕）：

```sh
NSP_FIXED_CLOCK=1 SIM_FRAMES=900 NSP_DUMP_EVERY=60 SIM_DUMP=$PWD/shots \
NSP_INPUT='90-92:SHOOT;150-152:SHOOT;210-212:SHOOT;270-272:SHOOT;330-332:SHOOT;\
400-402:SHOOT;460-462:SHOOT;520-522:SHOOT;580-582:SHOOT;640-642:SHOOT;700-702:ENTER;\
760-762:SHOOT;820-822:SHOOT;' ./sim
```

---

## 3. 资源档案

**仓库不含任何游戏数据。** 你需要一份合法拥有的 TH06（1.02h，或基于它的汉化版），
从中取出 5 个 `.DAT` 档案：`th06c_CM.DAT` `th06c_IN.DAT` `th06c_TL.DAT`
`th06c_ST.DAT` `th06c_ED.DAT`。

### 3.1 预处理

把原版 DAT 放进一个目录（例如 `game/original/`，该目录已被 `.gitignore` 排除），
然后跑：

```sh
python tools/prep_assets.py game/original game/prepped
```

产物是 `game/prepped/th06c_CM.DAT.tns` 等 5 个文件。`.tns` 只是后缀，内容仍是
PBG3 档案——这样计算器上能和程序放同一个文件夹。脚本也接受 `.DAT.tns` 作为输入，
所以可以对自己的输出重跑。

它做两件事（细节见脚本头部注释）：

* 5 张 640×480 的 JPEG 全屏画（logo / 标题 / 选人 / 音乐室 / 结算）解码后
  2×2 盒式滤波到 320×240，存成裸 RGB565（`NSRX` 小头 + 像素），运行时只需 memcpy；
* 其余所有条目原样透传——`.anm` 里的精灵矩形是**纹理像素坐标**，缩放图集会
  让每个精灵错位，所以 256×256 的图集一律不动。

### 3.2 上机

把 `game/prepped/*.DAT.tns` 与 `ntouhou.tns` 放进计算器同一个文件夹，运行即可。

---

## 4. UI 字体（可选）

暂停对话框的文字用一张 12×12 点阵表。**字表不在仓库里**：字体有版权，由它导出的
点阵属于衍生作品，所以由使用者本地生成。

```sh
python tns/tools/genfont.py --font /path/to/font.ttf
```

产物写到 `tns/v24_font/font_data.h`（已被 `.gitignore` 排除），下次构建自动编进去。
没有这个文件也能编：`src/platform/nsp_ui.cpp` 用 `__has_include` 探测，缺文件时退回
一张空字表，对话框仍画出边框与遮罩，只是不显示文字。

生成器做的事：把字符集（ASCII + GB2312 可达的全部码点 + `src/` 源码里出现的非 ASCII
字符）逐字用 Pillow/FreeType 在 4 倍尺寸上画好，BOX 降采样到 12×12，阈值二值化，
再打成 `NFNT` 容器（12 字节头 + 升序 u16 码点表 + 每字 18 字节，行主序 MSB first）。

选字体的建议：

* **专为 12 px 设计的像素字体最好**（Fusion Pixel、Zpix、Unifont）——笔画对齐像素网格；
* 轮廓字体（黑体/宋体）在 12 px 下会糊，因为 FreeType 的 hinting 目标是可读性而非像素对齐；
* 字体许可证要允许你使用；生成的 `font_data.h` 是你的责任，不随仓库分发。

`release/ntouhou.tns` 是唯一内嵌字表的产物，用的是 Fusion Pixel Font 12px（OFL-1.1）。

---

## 5. 排错

| 现象 | 原因 |
|---|---|
| 启动后停在黑屏，同目录有 `nsp_log.txt` | 档案不在同目录 / 名字不对（大小写敏感） |
| `[fs] … open failed` | 用了未预处理的档案（JPEG 仍在内）或漏了某个 `DAT` |
| `tns` 尺寸明显小于 1.7 MB | 编进了 `low` 变体的宏 |
| 链接报 `undefined reference to …freetype…` | SDK 的 `include/freetype2` 没编进去（重新构建 SDK） |
| 运行模拟器立刻退出 | 当前目录没有 `th06c_*.DAT.tns` |

日志：设备版写 `nsp_log.txt`（与程序同目录）；模拟器写 `sim_log.txt`。
`[frame] … t=… ms` 是每帧耗时，两次之间的差就是单帧毫秒数。
