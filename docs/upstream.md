# 与上游的关系

## 代码来源

```
happyhavoc/th06          反编译出的 TH06 游戏逻辑
      └── th06-sdl2      SDL2 分支，提供游戏侧代码树（CC0，已归档）
              └── nth06  平台层 + 320×240 软件光栅器（本仓库）
```

`src/` 与 th06-sdl2 的 `src/` 共享 83 个文件，其中 81 个被修改；另有 40 个文件
（`src/platform/`、`src/graphics/NspireGfx.*`、资源钩子）在上游没有对应物。改动规模来自两端：
上游的 D3D8/OpenGL 渲染与 SDL2 平台层被整体替换，游戏逻辑本身也做了 32 位 ARM 与
无 FPU 环境下的调整（定点数学、去异常、去 RTTI）。

## 为什么是独立仓库而不是 fork

v0.1 以独立仓库发布，不做 fork。理由是改动量：83 个共有文件里 81 个被改、另有 40 个新增文件，
没有可评审的补丁序列，fork 的 "compare" 视图只会显示两个几乎无关的代码树。

如果将来光栅器要回馈上游，可行的做法是实现 `GfxInterface` 的第四个后端
（现有后端为 `FixedFunctionGL`、`Software`、`WebGL` 与 Nspire 这一套），
由 `src/GameWindow.cpp` 的后端表选择；届时 `AnmManager`、`AsciiManager` 等
游戏侧文件不需要再改。

## 许可流向

th06 与 th06-sdl2 均为 CC0-1.0（不作任何保留），因此本仓库整体按 GPL-3.0 发布；上游仍可按 CC0 使用。游戏本体资源不属于这条链，
需要自备。
