# Changelog

## v0.1 — 2026-11-28

首个公开版本。项目名 **nth06**，计算器上的程序名 **`ntouhou.tns`**。能启动、能进 stage 并实机运行，不是能通关的完成品。

### 平台与构建

* Nspire CX / CX CAS 平台层：帧缓冲直写 LCD、Ndless 计时器、按键映射、
  PNG / JPEG(baseline) / inflate 自带实现、PBG3 档案读取。
* `tools/build.py`：Windows / macOS / Linux 通用的设备构建（不再依赖 bash 与
  macOS 专用的 `genzehn`）。
* `tools/zehn.py`：Ndless `genzehn` 的 Python 重实现，对同一 ELF 输出逐字节相同。
* `tools/build_sim.py` + `host/`：宿主机模拟器，共用同一份渲染器与游戏逻辑；
  固定时钟、脚本化输入、逐帧 PPM 出图。

### 渲染器（`graphics/NspireGfx.cpp`）

* 软件 span 光栅器：RGB565 / ARGB4444 / ARGB1555，覆盖/alpha/附加混合，顶点 diffuse 调制。
* GBA 级降级模式（默认）：无 z-buffer、alpha 只保留不透明与 50% 两档、
  整层预乘色查表——这是在 132 MHz ARMv5 上能跑到可玩的前提。
* 雾：`SetFogRange`/`SetFogColor` 真正生效；顶点上折进 alpha，RGB565 背景把 lerp
  烘进 tint 查表，每像素成本不变。
* 640→320 投影的右边缘补齐（原来最后一列恒为清屏色）。
* HUD 图集标签带 2×2 盒式预滤波（上传时算一次，消除 2:1 点采样的摩尔纹）。
* 大量可选诊断：纹理/帧缓冲/逐 call/逐精灵/深度 dump，全部 env 开关。

### 游戏

* 启动 → logo → 标题（含「東方」划入动画）→ 主菜单 → 难度/机体选择 → stage 1 实机运行。
* `Esc` 暂停：冻结画面并弹出点阵字对话框，再按恢复。
* 12×12 点阵字 UI 层（GB2312 + ASCII，NFNT 容器），用于暂停框等设备侧文字；
  字表由 `tns/tools/genfont.py` 本地生成，不随仓库分发。
* 汉化资源的 GBK 文本按码点解，不再按字节拆字。

### 资源流水线

* `tools/pbg3.py`：PBG3 档案读写。
* `tools/prep_assets.py`：把 640×480 的 JPEG 全屏画离线解码并 2×2 缩到 320×240
  裸 RGB565（`NSRX` 小头），其余条目原样透传以保持精灵坐标。

### 与 PC 版的逐像素对比

* 打通了以 PC 版（上游 `th06-sdl2`）为真值的按帧对比流程，修掉三处 x64 崩溃后才
  能跑到 stage。
* 游戏区平均绝对差从 50.4 降到 11.8（G/B 通道与 PC 版完全对齐）。
* 方法与量化见 [docs/parity.md](docs/parity.md)。

### 已知问题

* 结算画面偶发堆损坏（`0xC0000374`）。
* 无音频：`MidiOutput` / `SoundPlayer` 全部为 stub。
* 记分板仍有 3 处可见差异（面板底纹透出、`東方/魔鄉` logo 过亮、部分标签偏亮）。
* stage 2–6、Extra、Replay、存档未实测。

### 文档

- `README.md` 只保留简介与文档索引；安装步骤见 `docs/quickstart.md`，构建/资源/字表见
  `docs/building.md`，与上游的关系见 `docs/upstream.md`。

### 仓库内容

* 不含任何游戏数据：`.DAT` 档案由使用者从自己的副本预处理得到（`tools/prep_assets.py`）。
* 不含字体文件：`tns/v24_font/font_data.h` 由 `tns/tools/genfont.py` 本地生成并已 gitignore；
  缺这个文件时构建照常通过，只是暂停框不显示文字。
* 不含音频。
