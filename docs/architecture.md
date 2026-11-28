# 架构

## 1. 分层

```
                ┌────────────────────────────────────────────┐
  游戏逻辑      │ Supervisor / GameWindow / MainMenu /       │
  （上游代码）  │ Stage / Player / EnemyManager / Gui …      │
                └───────────────┬────────────────────────────┘
                                │ 只依赖两个抽象
                ┌───────────────┴────────────┬───────────────┐
                ▼                            ▼               │
      ┌──────────────────┐        ┌──────────────────┐      │
      │ GfxInterface     │        │ 平台层 (nsp_*)    │      │
      │ (graphics/*.hpp) │        │ 计时/输入/LCD/FS  │      │
      └────────┬─────────┘        └────────┬─────────┘      │
               ▼                           ▼                │
      ┌──────────────────┐        ┌──────────────────┐      │
      │ NspireGfx        │        │ platform/        │      │
      │ 软件光栅器        │        │ nsp_platform.cpp │◄─────┘
      └────────┬─────────┘        │ nsp_png/jpeg/…   │
               ▼                  └────────┬─────────┘
      ┌──────────────────┐                 ▼
      │ framebuffer      │────────►│ LCD blit (Ndless) │
      │ 320×240×16bpp    │         └───────────────────┘
      └──────────────────┘
```

关键点：**游戏逻辑完全不知道自己在计算器上**。上游的 `GfxInterface` 是一个状态机
式的图形 API 抽象（`SetBlendMode`/`SetTransformMatrix`/`BindTexture`/`Draw`），
`NspireGfx` 是它的一个实现，和上游的 Software/OpenGL/WebGL 后端平级。
`GameWindow.cpp` 里仍保留着上游的后端表，只是只剩一项：

```cpp
} s_RenderBackends[] = {{"Nspire RGB565 software rasterizer", NspireGfx::Init}};
```

如果以后要把后端还回上游（见 README 的「要不要 fork」），这里是唯一需要改回多项的地方。

## 2. 启动流程

```
main()                          src/main.cpp
 └─ Supervisor::RegisterChain()  建状态机：logo → 标题 → 菜单 → 游戏
     └─ GameWindow::CreateGameWindow()
         ├─ NspireGfx::Init()          申请 framebuffer、纹理表
         ├─ AnmManager::Initialize()   载入 ascii/front/… 的 .anm 与图集
         └─ 主循环
             ├─ Controller::GetInput()   读键位 → NSP_IN_* 位
             ├─ Chain::Run()             各状态更新
             ├─ GameWindow::Render()     画当前状态
             └─ NspireGfx::SwapBuffers() → LCD
```

## 3. 渲染链路（一次 draw call）

1. `AnmManager::DrawNoRotation/DrawOrthographic` 把 quad 展开成 4 个顶点，写进
   `g_PrimitivesToDrawVertexBuf`（位置、UV、diffuse 分离数组）。
2. `SetTextureFactor`/`SetColorOp`/`SetBlendMode` 等状态落到 `NspireGfx` 的成员。
3. `Draw(PRIM_TRIANGLE_STRIP, start, count)`：
   * 取世界/视图/投影矩阵，算出每个顶点的窗口坐标（16.16 定点）；
   * 按 `spanZ`、`constDepth` 判断这一 call 能不能走「整层常量」快速通路；
   * 三角形 → 水平 span，按纹理格式（565/4444/1555）与混合模式分派到模板化核：
     `NspSpanBlend4444Z` / `NspSpanGba4444Z` / `NspTintLayer` / 1-bit 遮罩拷贝……；
   * 同时累计 `g_NspireCallMs/Px/Prims/…` 供 `[cal2]` 日志。
4. `SwapBuffers()`：补右边缘列、按需 dump 纹理/帧缓冲、交给平台层 blit。

### 3.1 GBA 降级模式（默认开启）

ARMv5 上没有余力做逐像素软 alpha 与 z-buffer，所以默认把渲染模型降到 GBA 级别：

| 项 | 完整实现 | 降级模式 |
|---|---|---|
| 深度 | 逐像素 z 测试 + 写回 | 无 z-buffer，纯绘制顺序 |
| Alpha | 逐像素查表 + 6 次除法 | 只有两档：不透明 / 50%（`(d&0xF7DE)>>1 + (s&0xF7DE)>>1`） |
| 整层色 | 每像素乘 | 同一贴图 + 同一常数色时预先算好 tint 表，退化成遮罩拷贝 |

编译期用 `NSP_GBA_NO_DEPTH` / `NSP_GBA_ALPHA` 控制，运行时可用 `NSP_DEPTH=1`
回到旧行为（用于对比 `docs/parity.md` 里的 parity 构建）。

### 3.2 雾

雾在**顶点**上算完再折进 alpha，而不是逐像素：

```
f   = clamp((fogFar - z_view) / (fogFar - fogNear), 0, 1)
v.a = v.a * f
```

`z_view` 由窗口深度反推（`winZ * NSP_FOG_ZFAR / 65536`）。因为 GBA 模式只有两档
alpha，一旦雾生效，半透明的 4444 span 会被强制走连续 alpha 的核；而 RGB565 的
舞台背景仍留在 tint 查表通路（雾色被烘进表里），所以背景的每像素成本不变。

### 3.3 图集预滤波

所有 HUD 文字都是 16×16 的图，按 0.5 倍绘制 → 光栅器每 2×2 texel 只采一个。
上传 `front.png` 时对标签带做 2×2 盒式平均（`NspPrefilterRect2x2`），
于是 2:1 点采样恰好等于盒式滤波的结果，**运行时零开销**。

## 4. 与上游 th06-sdl2 的差异

83 个共有文件里 81 个被改动，主要理由只有三条：**没有 FPU**、**只有 32 MB 内存**、
**屏幕半分辨率**。

| 文件 | 改动 | 为什么 |
|---|---|---|
| `graphics/NspireGfx.cpp`（新增，4.8k 行） | 整个软件光栅器 | 没有 GPU |
| `AnmManager.cpp` | 顶点直接写数组、纹理槽复用、去色键、UV 定点化 | 软浮点太贵 |
| `GameWindow.cpp` | 帧循环、诊断日志、暂停框、右列补齐 | 设备节奏与调试需要 |
| `AsciiManager.cpp` | 字符宽度/行高按 320×240 调整 | 半分辨率 |
| `TextHelper.cpp` | 改成点阵字渲染（上游用 freetype 绘字） | 内存 + 没有字体运行时 |
| `FileSystem.cpp` | 只认 PBG3 档案 + 普通文件回退 | 计算器文件系统 |
| `MidiOutput.cpp` / `SoundPlayer.cpp` | 全部空实现 | 没有音频栈 |
| `Platform/*`（新增） | 计时、输入、LCD、PNG/JPEG/inflate | 替代 SDL2 |

## 5. 模拟器如何复用同一份代码

`host/host_platform.cpp` 实现与设备完全相同的平台接口，只是把：

* `NspireTimer` → `std::chrono`
* `NspireLcdBlit` → 写 PPM（`SIM_DUMP`）
* 物理键盘 → `NSP_INPUT` 脚本（帧号索引）
* `nsp_log` → `sim_log.txt`

于是 `sim` 与 `ntouhou.tns` 跑的是**同一份光栅器、同一份游戏逻辑**，模拟器里截到
的帧就是计算器上会显示的帧（这也是 `docs/parity.md` 能成立的前提）。

## 6. 容器与资源格式

* `.tns` = `zehn_loader.tns`(492 B) + zehn 段；zehn 段是带重定位表的压缩可执行体，
  由 `tools/zehn.py` 生成（对同一 ELF 与官方 `genzehn` 逐字节相同）。
* 资源档案是 PBG3（LZSS + 校验），运行时 `src/pbg3/` 按名索引；
  大图在 `tools/prep_assets.py` 里预先转成 `NSRX`（裸 RGB565/ARGB4444 + 小头）。
