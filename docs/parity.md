# 与 PC 版的逐像素对比

用户的要求是“stage 内 UI 和电脑版差太多，逐像素核对，做到一致”。这份文档记录方法、
量化结果，以及最后仍然存在的三处差异。

## 1. 参照帧从哪来

比对需要一份干净的 640×480 真值帧。做法是**编译上游 `th06-sdl2` 的 PC 版并按帧 dump**：

* 用 MinGW 编 96 个 TU（`-O2 -w -fpermissive -fsigned-char`，`-static`），跑软件 GL 后端；
* 强制窗口化 + 关闭 swap（无前台 DWM 表面时独占全屏的 `SDL_GL_SwapWindow` 会永久阻塞）；
* 关闭音频与所有会出现模态框的错误提示（`SDL_ShowSimpleMessageBox` 在无窗口管理器时
  会假装“卡死”）；
* 在 `RendererGL::EndFrame()` 里加 `glReadPixels` → PPM 的 dump，帧号 = EndFrame 计数；
* 用脚本化输入（`帧号:按键`）自动走进 stage。

顺带修了上游三处 x64 崩溃（都与把 32 位文件偏移当指针用有关），见
[status.md](status.md) 与提交说明——这些修复不影响画面，但没它们跑不到 stage。

得到的真值帧：stage 1 开场，右侧 HUD「最高得分 / 得分 / Player ★★ / Bomb ★★★ /
Power ○ / Graze ○ / 点 ○」，暗红徽记 + 红「紅」，右下 fps。

## 2. 比对方法

设备版和模拟器共用同一份 `src/`，所以模拟器出的 320×240 帧 = 设备帧。比对脚本只要：

```python
from PIL import Image
ref = Image.open('frame_pc.png').convert('RGB').resize((320, 240), Image.BOX)
ours = Image.open('frame_nspire.png').convert('RGB')
diff = ImageChops.difference(ref, ours)
```

区域划分：`field = x 0..200`、`hud = x 208..320`。评分用「平均绝对差」：

| 指标 | 含义 |
|---|---|
| `|diff|` | 该区域三通道 |ref-ours| 的均值（0..255） |

> 注意：两边的时间轴不同步（敌机、弹幕位置不同），所以**只有背景与 HUD 这类静态
> 区域能逐像素比**，动态区域只能比统计量。

## 3. 结果

### 3.1 修复前 → 修复后

| 区域 | 修复前 | 修复后 | 参考均值 |
|---|---|---|---|
| 游戏区 | (63.7, 77.8, 103.6)，`|diff|` **50.4** | (28.2, 21.1, 49.4)，`|diff|` **11.8** | (31.6, 21.5, 49.4) |
| HUD 面板 | (54.5, 45.4, 57.8)，`|diff|` **23.6** | (55.8, 46.7, 59.2)，`|diff|` **25.0** | (48.5, 46.8, 60.8) |

游戏区的 G/B 完全对齐，R 偏低约 3.4 个色阶（雾色混入造成的量化偏差）。
HUD 的均值接近，但 `|diff|` 没降——说明剩余误差集中在少数精灵（见 §5）。

### 3.2 一共查到并修掉的四件事

1. **雾被整个丢弃**。`SetFogRange`/`SetFogColor` 是空 stub，`Stage.cpp` 里三行
   `SetRenderState(D3DRS_FOG*)` 被注释。stage 的 `skyFog` 是
   `near=310 far=900 color=(16,0,32)`，缺了它整幅背景亮了 2.2 倍。修法是
   在顶点上算雾因子折进 alpha，RGB565 背景则把 lerp 烘进 tint 查表。
2. **右边缘 1px 黑列**。640→320 的投影是把 640 宽映射到 319.5，`rowEnd` 最多到 319，
   最后一列永远保留清屏色；`SwapBuffers` 里把第 318 列复制过去。
3. **HUD 文字“被多次绘制”**（用户原话）。真相是图集二次采样：`front.png` 里
   「最高得分/得点」是 16×16 汉字，按 0.5 倍绘制 → 每 2×2 texel 只采一个，
   而汉化图里字身和阴影本来就叠在一起，于是糊成粗白块 + 青/品红噪点。
   修法是对标签带做 2×2 盒式预滤波（上传时算一次，运行时零成本）。
4. **同尺寸重传把资产名清空**，导致 (3) 的预滤波一直是死代码——`SetTextureImage`
   现在只在尺寸变化时清名。

### 3.3 被否证的假设

排查过程中确认「不是这些原因」，记录下来免得后人重走：

* **同一帧重复绘制**：单帧 VM trace 显示每个 HUD 精灵每帧恰好 1 次；draw chain
  每帧恰好跑 1 次。
* **字符串/编码问题**：两棵树打印出的 HUD 字符串十六进制完全相同（纯 ASCII 数字）。
* **精灵表解析错误**：port 与 PC 解析出的 `front.anm` 24 个 sprite 的
  offset/size 逐条相同。
* **纹理上传错误**：从帧缓冲 dump 出的 texture 18 转置后与 `front.png` 的
  MSE ≈ 15（量化级），槽位绑定也对（`sp=657` 绑的就是 front.png 那一槽）。
* **GBA 两档 alpha**：用 `-DNSP_GBA_NO_DEPTH=0 -DNSP_GBA_ALPHA=0` 编 parity 变体，
  面板 `|diff|` 反而略差（22.49 vs 22.31）。
* **面板瓦片被点采样**：对瓦片区做预滤波与不做，输出**逐像素相同**。

## 4. 诊断手段

排查时在**本地调试树**里临时加过几类探针（纹理 dump、逐 draw call 帧缓冲、
逐精灵 VM trace、逐 call 深度日志）。它们不是产品代码，没有进仓库，但方法值得记下：

| 探针 | 怎么加 | 看到了什么 |
|---|---|---|
| 纹理 dump | 在 `SetTextureImage` 末尾把纹理按 kind 转 PPM（列主序，看之前转置） | `front.png` 落在第 18 槽、内容与源 PNG 的 MSE ≈ 15 |
| 逐 call 帧缓冲 | 在 `Draw()` 入口把当前 framebuffer 落盘，限前 N 次 | call 0（舞台背景，`tex=11`）就铺满了整屏，包括记分板区域 |
| 逐精灵 trace | 在 `AnmManager::DrawNoRotation` 打印 sprite 下标/来源文件/UV/位置 | 每个 HUD 精灵每帧只画 1 次，UV 与 `front.anm` 表逐条吻合 |
| 深度日志 | 打印每个 call 的 `spanZ`/混合模式/常量色 | 只有背景层有非零深度（203..235），其余全是 0 |

仓库里保留的常驻开关见 [status.md](status.md) 的调试开关表
（`NSP_CALL_DUMP`、`NSP_DUMP_TEX`、`NSP_SUFDBG`、`NSP_SIG` 等）。

## 5. 仍然存在的三处差异

1. **面板底纹透出**：面板瓦片带半透明 texel alpha，而舞台背景铺满 320 宽，于是背景
   花纹透过面板。PC 版把游戏区画在更窄的 viewport 里，面板落在清屏色上。
   正解是裁 playfield，v0.1 没做。
2. **`東方/魔鄉` 大 logo 过亮**：两侧 draw 时颜色都是 `0xFFFFFFFF`、`blendMode=0`，
   差异只能来自 anm 脚本驱动的 alpha 斜坡，未定位。
3. **`Power`/`Graze`/`最高得点` 标签偏亮**：同 (2)。

另外，**16px 汉字在 320×240 上只剩 8px** 是物理上限，不是可修的 bug：
除非重绘一套 8×8 的 HUD 字模，否则笔画必然交汇。
