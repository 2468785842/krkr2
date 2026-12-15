GPU 单纹理滤镜不接受零纹理 ApplySelf 调用

Status: implemented

## 问题

`LayerBitmapIntf` 的 `ConvertAlphaToAddAlpha` / `ConvertAddAlphaToAlpha` / `DoGrayScale` /
`AdjustGamma` / `AdjustGammaForAdditiveAlpha` 调 `OperateRect(method, tar, reftar, rctar,
tRenderTexRectArray())`（0 张纹理）。GPU 侧 `TryGpuFilter` 只认恰好 1 张纹理，这类调用在
`FallbackKind::Geometry` 下被拒绝，`RefuseCpuComposition` 抛
`GPU backend: refusing CPU composition for method=AlphaToAdditiveAlpha kind=geometry
rect=(0,0,264,264) site=OperateRect reason=几何条件不满足`。

复现（散装目录样本 `<GAME_ROOT>` 的私有副本，debug/release 均如此）：
启动到 `uisystem.tjs` 的 `SysTransitionEffect` 调 `layer.convertType(dfAlpha)` 时抛错；
`TVPExecuteStartupScript` 记录 `Startup script failed before Initialize fallback` 后在
半初始化状态重新执行 `system/Initialize.tjs`，第二次初始化里 `keybinder.tjs` 的
after-init 回调读到 `SystemConfig.ShortCutInitialPadKeyMap` 为空，再抛
`Cannot convert the variable type (() to Object)`。后者是前者的级联，不是独立缺陷；
改脚本补定义只会跳过症状且仍走失败回退。

## 根因与修法

旧软件 `OperateRect` 的 0 纹理分支传 `DoRender(tar, rctar, nullptr, rctar, reftar, rctar,
nullptr, rctar)`，即源由 `reftar` + `rctar` 充当。GPU 侧现在同样处理：

- `TryGpuFilter` 接受 `textures.size()==0`（非 `fillOnly`）并把 `src=reftar`、`rcsrc=rctar`；
  `textures.size()>1` 仍记 `geometry`。
- `TryGpuCopy` 对上述五个方法名的 0 纹理调用提前返回 `false`，不再先误记一次 `geometry`
  回退（由 `TryGpuFilter` 接管或给出真实拒绝原因）。
- 兼容源与目标为同一纹理：`selfCopy` 跳过 `CopyRect`，直接对矩形执行 filter（沿用原逻辑）。

## 验证

- `cmake --build out/macos/debug --target krkr2 sdlgpu_tests` 通过。
- 新增 `sdlgpu_tests` 用例 “Filter self-apply ops accept the zero-texture engine form”：
  五个算子的 0 纹理调用与 tvpgl oracle 逐字节一致且记 `接管`；`DoGrayScale` / `AlphaToAdditiveAlpha`
  / `AdditiveAlphaToAlpha` / `AdjustGamma` / `AdjustGamma_a` 原有用例仍通过。
- `sdlgpu_tests` 的 “wrong texture count and empty/reversed target rects record a fallback kind”
  通过，0 张纹理以外的空矩形等分类未变。
- 同一散装游戏私有副本用 debug krkr2 无头跑 120 帧：无异常、无 `Startup script failed`、
  `[gpu-fallback]` 无 `geometry` 记录，`live=True` 并截到标题/版权画面。

## 未验证与边界

- 只跑到标题画面；完整剧情、窗口路径、音视频未验证。
- 其他 0 纹理调用形态（若未来出现）仍按 `Geometry` 拒绝，不静默回退。
