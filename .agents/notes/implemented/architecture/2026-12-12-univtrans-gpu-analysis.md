# UnivTransBlend 通用转场上 GPU：语义、接口与实施注意

Status: implemented

G2 的技术分析与落地记录（[完全 GPU 后端计划](../../archived/architecture/2026-12-11-full-gpu-backend-plan.md)）。
实现量比前几个算子大：**双源 + 8 位规则掩码 + 256 项 32 位查表**，且有一条 207 行的分支选择路径。

## 现状（2026-12-13）

三个名字 `UnivTransBlend` / `_d` / `_a` 都在 GPU 上接管，lerp 路径与 `vague < 512` 的 switch
阈值路径都做了；派发在 `SdlGpuRenderManager::TryGpuUnivTrans`，按方法名选变体，**不在**
`IsSupportedName` / `LookupDstBlend` 两张表里（这两张表回答的是双采样混合算子）。着色器是
`cpp/core/visual/backend/sdlgpu/shaders/gpu_univtrans.frag`，`BlendTable` 由 CPU 侧用软件同一个
`TVPInitUnivTransBlendTable` 生成后上传成 R8 256x1，不在着色器里重算。

| 变体 | 语义 | 落地 |
|---|---|---|
| `UnivTransBlend`（`_c`） | `opa = table[rule]`，再按通道掩码 lerp，alpha 位丢弃 | 提交 `3ece3c12` |
| `UnivTransBlend_d` / `_a` | `_d` 用 sopa 表求强度、alpha 位插值；`_a` 走 `TVPBlendARGB` 四通道 lerp | 提交 `402b103d` |
| switch 路径（`vague < 512`） | 按规则阈值在 src1/src2 之间选择并处理过渡带 | 提交 `c5b246ca` |

证据：算子级以 `tvpgl` 的 `TVPUnivTransBlend*` 为 oracle 逐字节对拍（三次"oracle 转绿"的提交）；
场景级 `sd-transition-runtime`（`tests/unit/core/visual/CMakeLists.txt` 注册）在全量
`ctest`（443 个用例）里通过。门槛以外的引用面：tslm 的转场走 `ConstAlphaBlend_SD*`，不经过这里，
所以引擎级覆盖靠 `sd-transition` 夹具。

回退可见性：三条边界各记一类——`transSwitch`（switch 路径被拒）、`transVariant`（变体语义未支持，
现在应为 0）、`transParam`（取不到 `vague`/`BlendTable` 参数）。语义见
[回退类别](../../../../docs/subsystems/render-presentation.md#回退类别gpu-fallback)。

## 仍未做 / 风险

- 没有专门采"转场帧里 `[gpu-fallback]` 不出现这三个名字"的窗口 parity 数据；现有证据是
  oracle 单测 + `sd-transition-runtime` + 回退类别可见性。
- `_a` 变体的 alpha 处理与 `_c` 不同，三条路径不共用着色器分支，改动时三条都要重跑 oracle。
- 表只在写 `phase` 时重算（写 `vague` 不重算），接管复刻了同一时序；改参数写入顺序会改变过渡帧。
- 首版失败与 G4b/G4c 的残差定位见[过程记录](2026-12-12-univtrans-gpu-analysis.log.md)。

## 软件语义（`cpp/core/visual/render/RenderManager.cpp` 的 `tTVPRenderMethod_UnivTransBlt`）

三个方法名共用同一套渲染方法类，只是 `Func`/`FuncSwitch`/`FuncInitTable` 三组函数指针不同：

| 方法名 | 注册处 | 表初始化 | 主函数 |
|---|---|---|---|
| `UnivTransBlend_d` | `RenderManager.cpp:2972` | `TVPInitUnivTransBlendTable_d` | `TVPUnivTransBlend_d` / `..._switch_d` |
| `UnivTransBlend_a` | 同文件相邻 | `..._a` | `..._a` / `..._switch_a` |
| `UnivTransBlend` | 同文件相邻 | `...` | `TVPUnivTransBlend` / `..._switch` |

**注意 `_d`/`_a` 的表初始化只是别名**（`tvpgl.cpp:4598-4609` 都转调 `TVPInitUnivTransBlendTable_c`），
差别在混合函数的通道掩码与 alpha 处理，不在表。

`DoRender` 的输入是**四个纹理**：`_src`（src1）、`_dst`（src2，注意是读）、`_rule`（8 位规则掩码）、
`_tar`（写目标）；另加 `BlendTable[256]`（32 位）与两个整数参数 `phase`、`vague`。

`PartialProc` 按 `vague` 分两条路（`RenderManager.cpp:1868-1903`）：

- `vague >= 512`：逐像素 `Func(tar, src, dst, rule, BlendTable, w)`。
  `TVPUnivTransBlend_c`（`tvpgl.cpp:4612` 起）为 `opa = table[*rule]`，再按
  `s1 + ((s2 - s1) * opa >> 8)` 分通道混合（R/B 用 `0xff00ff` 掩码、G 用 `0xff00`），
  **alpha 保持 src1**。定点整数、`>>8` 截断。
- `vague < 512`：逐像素 `FuncSwitch(..., w, src1lv = phase, src2lv = phase - vague)`。
  `TVPUnivTransBlend_switch_d_c`（`tvpgl.cpp:4934`，到下个变体 5141，约 207 行）按规则的
  阈值比较在 src1/src2 之间选择并处理过渡带。

## 参数读取方式

方法类是 static 单例，参数经 `SetParameterInt` 写入：`phase` = id 0、`vague` = id 1
（`RenderManager.cpp:1838-1857`）。`SetParameterInt(0, v)` 会立刻重算 `BlendTable`，
`vague` 只存值、**不重算表**——所以 `phase` 必须在 `vague` 之后或同批写入，否则表用旧 vague。
GPU 侧接管时必须像 `AdjustGamma`/`DoBoxBlur` 那样补 `QueryParameterInt`，否则会
"取不到参数"静默回退（见 G1 的教训）。

## GPU 实施要点

1. **表**：`BlendTable` 是 256×`tjs_uint32`。原样上传成 R32 纹理（或拆成 RGBA8 两张），
   不在着色器里重算——重算会引入浮点差。注意 `opa = table[rule]` 用的是 32 位值，
   不是 8 位，别按灰度图采样。
2. **规则掩码**：`_rule` 是 `TVPTextureFormat::Gray` 的 8 位纹理，按 `(rcrule.left, rcrule.top)`
   取；它与绘制矩形同尺寸。
3. **双源 + 目标**：`src1`、`src2` 都只读，目标是第三个纹理，可以直接渲染到目标而不需要目标快照
   （这点比 `AlphaBlend_d` 简单）。
4. **两条路**：`vague >= 512` 的 lerp 路径可以单着色器完成。`vague < 512` 的 switch 路径
   有 207 行阈值分支，当时的建议是"先只接管 lerp、switch 路径按回退计数"；实际两条都接管了，
   switch 路径的拒绝仍记 `transSwitch`，保持可见。
5. **几何**：接管要求四个 rect 同尺寸（软件有 assert），否则记回退。
6. **验收**：`tests/smoke/repros/fixtures/sd-transition` 两后端对拍；单测以
   `TVPUnivTransBlend_c` 等为 oracle 逐字节比对，并断言 `TakenOverOnGpu`。
   注意 tslm 的转场走 `ConstAlphaBlend_SD*`，不经过这里，所以引擎级覆盖要靠
   `sd-transition` 夹具或 `UnivTransBlend` 的真实调用点（`TransIntf.cpp:849/929`）。

## 风险

- `_a` 变体的 alpha 处理与 `_c` 不同，不能假设三者可共用一条着色器路径；需分别对 oracle。
- 表在 `vague` 变化时不变、只在 `phase` 写入时重算，是软件侧既有的不对称；接管时要复刻
  同一时序，否则过渡帧与软件不一致。
- 若只做 lerp 路径，必须在 `[gpu-fallback]` 汇总里能看到 switch 路径的次数，否则
  "G2 完成"会是假象。

## 过程记录

首版失败（oracle 差 236 级）、G4b 的门与 G4c 的两个真问题（`packOf` 多乘 255、
`rcclip` 原点被减两次）连同当时的实测数字见[同名过程记录](2026-12-12-univtrans-gpu-analysis.log.md)。
