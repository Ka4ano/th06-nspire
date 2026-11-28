# 当前功能 · 待实现 · 局限

v0.1 的诚实清单。每一项都标了判断依据（实机验证 / 模拟器验证 / 仅代码推断），
不要把“代码路径相同”当成“验证过”。

---

## 1. 已实现

### 1.1 平台层（`src/platform/`）

| 功能 | 说明 |
|---|---|
| 帧缓冲 | 320×240×16bpp，列主序 `fb[x * 240 + y]`，直接 blit 到 Ndless 的 LCD 缓冲 |
| 计时 | Ndless 计时器，`NspireSleep`/帧步进；支持固定步长 |
| 输入 | 完整映射 `NSP_IN_*`（方向、SHOOT、BOMB、FOCUS、MENU、SKIP、ENTER、PAUSE、QUIT） |
| 解码 | 自带 **inflate**（PBG3 的 LZSS+deflate 路径）、**PNG**（`nsp_png.cpp`）、**JPEG**（`nsp_jpeg.cpp`，仅 baseline） |
| 文件系统 | PBG3 档案读取（`src/pbg3/`），支持 `th06c_*.DAT.tns` |
| 点阵字 UI | `nsp_ui.cpp`：12×12 字形（NFNT 容器，字表本地生成、可缺省）、对话框、文字排布 |
| 日志 | `nsp_log()` 写 `nsp_log.txt`，含 `[frame]`/`[heap]`/`[tex]`/`[call]` 等诊断行 |

### 1.2 渲染器（`src/graphics/NspireGfx.cpp`，4.8k 行 / 183 KB）

| 功能 | 说明 |
|---|---|
| span 光栅化 | 三角形 → 水平 span，按纹理格式分派的模板核（565 / 4444 / 1555） |
| 纹理格式 | RGB565、ARGB4444、ARGB1555；色键在解码期消解为 alpha |
| 混合 | 关闭 / alpha / 附加；顶点 diffuse 调制（`NspDiv255` 链） |
| **GBA 降级模式** | 默认开启：无 z-buffer（纯绘制顺序）、alpha 只有不透明与 50% 两档、整层预乘色查表。ARMv5 上这是能跑起来的关键 |
| 雾 | `SetFogRange`/`SetFogColor` + 顶点 alpha 折入；RGB565 背景把 lerp 烘进 tint 查表，仍是每像素一次查表 |
| 图集预滤波 | `NspPrefilterRect2x2`：标签带在上传时做 2×2 盒式平均，抵消 2:1 点采样的摩尔纹 |
| 右边缘补齐 | 640→320 投影只到 319.5，`SwapBuffers` 把第 318 列复制到第 319 列 |
| 统计/调试 | 每帧 `[frame]`（耗时、draw 数、像素数、fast/lean 命中率）、逐 call `[cal2]`、纹理 dump、VM trace、深度日志（全部 env 开关，见下） |

调试开关（编译进固件，运行时读环境变量——模拟器用；设备版需用 Ndless 的 env 机制）：

| 开关 | 作用 |
|---|---|
| `NSP_DEPTH=1` | 运行时打开深度测试（覆盖默认的 GBA 降级） |
| `NSP_BG_DEPTH` | 单独给背景层开深度 |
| `NSP_NO_ATLASFILTER` | 关掉 `front.png` 标签带的 2×2 预滤波 |
| `NSP_FOG_ZFAR=<z>` | 雾的深度标定常数（默认 900） |
| `NSP_CUTOUT` | 把软 alpha 硬化为 1-bit 遮罩（实验用，默认关） |
| `NSP_NO_FAST` / `NSP_NO_TINT` / `NSP_NO_COPYTINT` / `NSP_NO_FLAT` / `NSP_NO_FAST_COPY` / `NSP_NO_FAST_ARGB` / `NSP_NO_NORM` / `NSP_NO_ADD` | 逐个关掉对应的快速通路，用于 A/B 性能对照 |
| `NSP_CALL_DUMP` + `NSP_CALL_F0/F1` | 在指定帧区间打印逐 draw call 的纹理/像素数/耗时 |
| `NSP_DUMP_TEX` | 前 8 个 draw call 时把纹理表 dump 出来 |
| `NSP_TF` / `NSP_TT` | `NSP_TRACE_DRAW` 构建下限定 trace 的帧区间（默认 150..151） |
| `NSP_WHY_FROM` | 从第几帧开始输出 `why` 位掩码 |
| `NSP_SUFDBG` / `NSP_SUFDBG2` / `NSP_SIG` | 后缀缓存 / 帧签名缓存的诊断输出 |
| `NSP_HEAP_SHIFT=<bytes>` | （仅模拟器）偏移堆起点，用来复现与内存布局相关的行为 |

### 1.3 游戏逻辑（armv5 适配）

| 功能 | 依据 |
|---|---|
| 启动 → logo → 标题（含「東方」划入动画） | 实机 + 模拟器 |
| 主菜单（Start / Extra / Practice / Replay / Score / Music Room / Option / Quit） | 实机 + 模拟器 |
| 难度与机体选择 | 实机 + 模拟器 |
| stage 1 全要素：背景瓦片、敌机与 ECL 脚本、弹幕、道具、自机（含低速/判定点）、HUD、stage 横幅 | **实机验证** |
| 暂停（`Esc` 冻结画面 + 恢复） | 模拟器验证 |
| 点阵字对话框（暂停菜单文字） | 模拟器验证 |

### 1.4 工程设施

* `tools/build.py`：Windows/macOS/Linux 通用的设备构建（不需要 bash）。
* `tools/zehn.py`：Ndless `genzehn` 的 Python 重实现，输出**逐字节相同**。
* `tools/build_sim.py` + `host/`：宿主机模拟器，能固定时钟、脚本化输入、逐帧出 PPM。
* `tools/pbg3.py` / `tools/prep_assets.py`：资源抽取与预处理。
* `docs/parity.md`：与 PC 版逐像素对比的方法与量化结果。

---

## 2. 部分实现 / 未验证

| 项 | 状态 | 说明 |
|---|---|---|
| stage 2–6 | ⚠️ 未实测 | 走的是同一套 ANM/ECL/STD 代码，但每关的 `.std` 对象布局、背景图集、ECL 指令组合都不同，**不能假定能跑** |
| Extra Start | ⚠️ 未实测 | 同上，且 Extra 的敌机脚本更重 |
| 结算画面 | ⚠️ 能进能画，**偶发崩溃** | 见 §4.1 |
| Replay 录制/播放 | ⚠️ 未验证 | `ReplayManager.cpp` 被大幅精简（18 KB vs 上游 47 KB） |
| 存档 / 最高分 | ⚠️ 未验证 | 需要往计算器文件系统写 `score.dat` 之类，未做掉电/权限测试 |
| Practice / Music Room | ⚠️ 未验证 | 菜单项在，进去之后的子流程没走通 |
| 帧率 | ❓ 未标定 | 只有 `[frame] t=` 日志可用；stage 内实测数字还没有 |
| 汉化文本 | ⚠️ 部分 | 资源是 GBK 汉化版，`NspNextCodepoint` 按 GBK 解；点阵字表覆盖 GB2312，缺字会画横线 |
| 日语原版 | ⚠️ 未验证 | 构建宏 `TH_LANG_JP=1`，但 Sjis 转换表与 GBK 表是两套，切回日语未测 |

---

## 3. 未实现

| 项 | 状态 |
|---|---|
| **音频（BGM）** | ❌ `MidiOutput.cpp` 全空实现（上游 15 KB → 这里 1.3 KB） |
| **音频（音效）** | ❌ `SoundPlayer.cpp` 全空实现（上游 13 KB → 这里 0.9 KB） |
| 中途退出到标题 | ❌ 只能 `Menu` 键结束进程 |
| 设置项持久化 | ❌ Option 里的开关不落盘 |
| 多语言切换 | ❌ 编译期决定 |

---

## 4. 已知问题

### 4.1 结算画面堆损坏（0xC0000374）

模拟器里能复现：进入结算 / 双脉冲暂停序列后进程以 `0xC0000374`
（`STATUS_HEAP_CORRUPTION`）退出。没有定位到具体写入点，怀疑是
`ResultScreen` 与 `AnmManager` 的 VM 复用路径上有越界写。**上机前请注意**：
实机上大概率表现为直接重启或白屏。

### 4.2 HUD 剩余三项

逐像素对比（见 `docs/parity.md`）后仍有三处可见差异，都只在记分板上：

1. **面板底纹透出**：面板瓦片本身带半透明 texel alpha，而舞台背景铺满 320 宽，
   于是背景花纹透过面板；PC 版把游戏区画在更窄的 viewport 里，面板落在清屏色上。
   正解是把 playfield 裁到 play area，v0.1 没做。
2. **`東方/魔鄉` 大 logo 过亮**：两侧 draw 时都是 `color=0xFFFFFFFF`、`blendMode=0`，
   差异只能来自 anm 脚本驱动的 alpha 斜坡，未定位。
3. **`Power`/`Graze`/`最高得点` 标签偏亮**：同 (2)。

### 4.3 雾的深度标定是经验值

雾因子用 `z_view = winZ * NSP_FOG_ZFAR / 65536` 反推，`NSP_FOG_ZFAR` 默认 **900**
（= stage 1 的 `fogFar`）。这个映射是在 stage 1 上按颜色统计拟合出来的（残差 < 1 个
色阶），换关卡可能需要重标。正确的做法是把 view-space z 直接从光栅器带下来。

### 4.4 色键未实现

`AnmManager::LoadTexture` 里明确不去色键（"an equivalent doesn't exist in OpenGL"），
`stg1bg.png` 里那片黄绿色 `(184,190,53)` 按不透明上传。目前没有精灵采样到那片区域，
所以看起来正常——**如果有哪一关的背景露出黄绿色块，就是这里**。

### 4.5 位图字体是“够用”级

12×12 点阵上屏先按面积平均降到 8×8（因为游戏按 640×480 画、
面板只有 320×240，光栅器每 2×2 texel 只采一个）。中文笔画偏挤，是**物理天花板**，
见 §5。字表由 `tns/tools/genfont.py` 本地生成、不随仓库分发；没有字表时暂停框
只画边框不画字，构建不受影响。

---

## 5. 硬性限制（不是 bug，是这台机器）

| 限制 | 后果 |
|---|---|
| CPU 132 MHz ARM926EJ-S，**无 FPU** | 所有浮点走软浮点；矩阵/UV 计算都很贵，所以能预计算的（tint 表、纹理预滤波）全部离线或上传时算 |
| **无 GPU** | 全部像素由 CPU 逐点画；`NspireGfx` 里到处是按“每像素几条 ALU”设计的快速通路（1-bit 遮罩拷贝 ≈ 104 ns/px） |
| 32 MB RAM | 24 个纹理槽 × 256×256×2 B ≈ 3 MB，加上三缓冲 surface；`[heap] new/surf/tex` 就是为此打的 |
| **320×240 半分辨率** | 游戏按 640×480 绘制，所有精灵 0.5 倍、点采样。16px 的汉字落地只有 8px，重叠笔画必然糊；这不是渲染 bug，除非重绘图集 |
| GBA 级混合 | 默认无 z-buffer、alpha 只有两档。做逐像素等于 PC 版需要连续 alpha + 深度，代价是帧率 |
| 无键盘 | 手柄式的按键布局，没有鼠标，所以 PC 版的 UI 交互（拖动、滑条）都被简化 |

---

## 6. 待办（按建议优先级）

1. **结算崩溃**（§4.1）。有模拟器 + minidump + `addr2line` 的完整链路，成本最低收益最高。
2. **帧率标定**：跑一遍 `[frame]`/`[call]` 日志，把 stage 内每层的 px/ms 摊开，
   按“哪一层 88 ms 就砍哪一层”的思路做（雾、半透明罩层是最肥的候选）。
3. **stage 2–6 实测**：每关进一次，记录崩溃点/画面错误，逐个修 `.std` 相关路径。
4. **playfield viewport 裁剪**（§4.2-1）：一并解决面板底纹透出。
5. **音效**：至少 SE。Nspire 没有现成混音器，需要自己写 DMA/定时器驱动的 PCM 输出。
6. **上游化**：把 `NspireGfx` 作为 `GfxInterface` 的第四个后端回到 th06-sdl2，
   ARMv5 的差异用 `#ifdef` 隔离（见 README 的“要不要 fork”）。
7. **雾的 z 传递**（§4.3）：从光栅器直接拿 view-space z，替掉经验常数。
