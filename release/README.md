# release — nth06 v0.1

## ntouhou.tns

| | |
|---|---|
| 文件 | `ntouhou.tns` |
| 大小 | 1693924 字节（492 loader + 1693432 zehn） |
| SHA256 | `869c4261bf3b28db87f31415f60c6e34e0fd26b1e8e408506d0716c32805af2d` |

运行环境：TI-Nspire CX / CX **CAS**，OS 4.4.0 + **Ndless r2023**（zehn 的
`ndless-rev-min = 2004`）。

## 上机步骤

1. 把 `ntouhou.tns` 和 5 个资源档案放进计算器**同一个文件夹**：

   ```
   ntouhou.tns
   th06c_CM.DAT.tns
   th06c_IN.DAT.tns
   th06c_TL.DAT.tns
   th06c_ST.DAT.tns
   th06c_ED.DAT.tns
   ```

   档案要先用 `python tools/prep_assets.py` 处理过（见 [../docs/building.md](../docs/building.md) 第 3 节）。
   本仓库**不包含**这些档案。

2. 在计算器上运行 `ntouhou.tns`。

按键见 [../docs/quickstart.md](../docs/quickstart.md)。

## 性能（v0.1 的实际状态）

| 场景 | 帧率 |
|---|---|
| 标题 / 主菜单 / 选人 | 数十 fps |
| **stage 内** | **个位数 fps** |

全部像素由 CPU 逐点画，132 MHz ARM926EJ-S 没有 GPU、没有 FPU，所以 stage 内弹幕一多
就只有个位数帧率。这是当前版本的真实水平，不要期待流畅；后续版本会继续压渲染开销。

暂停框的点阵字由 Fusion Pixel Font 12px（OFL-1.1）生成；仓库本身不含字体，
自行构建时用 `tns/tools/genfont.py` 生成即可。

## 已知问题（v0.1）

* 无音频。
* 结算画面偶发堆损坏崩溃（`0xC0000374`）。
* stage 2–6、Extra、Replay、存档未实测。

完整清单见 [../docs/status.md](../docs/status.md)。
