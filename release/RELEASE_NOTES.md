東方紅魔郷（TH06 v1.02h）在 TI-Nspire CX / CX CAS 上的移植

- 启动 → logo → 标题 → 主菜单 → 难度/机体选择 → stage 1 实机运行
- 平台层与 320×240 软件光栅器从零重写：CPU 逐像素绘制，没有 GPU 可用
- **stage 内帧率只有个位数 fps**（标题与菜单快得多）；当前版本就是这个速度，后续再优化
- 暂停菜单（Esc）：继续 / 退出，方向键选择、Enter 确认
- 无音频；stage 2–6 / Extra / Replay / 存档 未实测；结算画面有已知堆损坏崩溃

详见仓库内 `docs/status.md`。

`ntouhou.tns` 1,693,924 字节，SHA256 `869c4261bf3b28db87f31415f60c6e34e0fd26b1e8e408506d0716c32805af2d`。

### 安装

1. 计算器安装 Ndless r2023（实测 OS 4.4.0 + r2023）
2. 下载本 Release 的 `ntouhou.tns`
3. 自备 5 个资源档案 `th06c_{CM,IN,TL,ST,ED}.DAT.tns`
   （做法见 `docs/building.md` 第 3 节；本仓库不提供、也不应传播游戏资源）
4. 全部放进计算器同一文件夹，运行 `ntouhou.tns`

暂停框的点阵字由 Fusion Pixel Font 12px（OFL-1.1）生成；仓库本身不含字体，
自行构建时用 `tns/tools/genfont.py` 生成即可。

### 已知问题

- 无音频（BGM/音效均为空实现）。
- 结算画面偶发堆损坏（`0xC0000374`）。
- HUD 记分板还有三处与 PC 原版不同（详见 `docs/parity.md`）。
- stage 2–6、Extra、Replay、存档未实测。
