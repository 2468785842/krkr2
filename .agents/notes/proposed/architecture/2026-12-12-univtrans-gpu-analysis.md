# UnivTransBlend 通用转场上 GPU：语义、接口与实施注意

Status: proposed

G2（`t3`）的技术分析。实现量比前几个算子大：**双源 + 8 位规则掩码 + 256 项 32 位查表**，
且有一条 207 行的分支选择路径。本文只记录已核实的语义与落点，代码未动。

## 软件语义（`cpp/core/visual/RenderManager.cpp` 的 `tTVPRenderMethod_UnivTransBlt`）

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
   有 207 行阈值分支，建议先只接管 lerp 路径、switch 路径按回退计数（`FallbackKind` 需新增一类
   或复用 `geometry`），把它做成**可见的缺口**而不是静默回退；这符合 C6"不静默失效"。
5. **几何**：接管要求四个 rect 同尺寸（软件有 assert），否则记回退。
6. **验收**：`tools/game-smoke/repros/fixtures/sd-transition` 两后端对拍；单测以
   `TVPUnivTransBlend_c` 等为 oracle 逐字节比对，并断言 `TakenOverOnGpu`。
   注意 tslm 的转场走 `ConstAlphaBlend_SD*`，不经过这里，所以引擎级覆盖要靠
   `sd-transition` 夹具或 `UnivTransBlend` 的真实调用点（`TransIntf.cpp:849/929`）。

## 风险

- `_a` 变体的 alpha 处理与 `_c` 不同，不能假设三者可共用一条着色器路径；需分别对 oracle。
- 表在 `vague` 变化时不变、只在 `phase` 写入时重算，是软件侧既有的不对称；接管时要复刻
  同一时序，否则过渡帧与软件不一致。
- 若只做 lerp 路径，必须在 `[gpu-fallback]` 汇总里能看到 switch 路径的次数，否则
  "G2 完成"会是假象。
## 2026-12-12 首版实现失败记录（已 revert）

首版 GPU 实现（提交 `85f53119`，已用 `97adaf3e` revert）包含了着色器内计算
BlendTable、三采样器与 `TryGpuUnivTrans`。用 tvpgl 的 `TVPUnivTransBlend` 做
oracle 逐字节比对后，**硬件结果与软件/oracle 相差 236 级**（`max_delta=236`），
说明像素语义没有对齐。已确认不是绑定顺序问题（生成的 MSL 签名已核对并修正）。

因此该实现**不可信**，已整体撤销，引擎回到软件回退。重做时建议：

1. 不要"另写一遍公式"，而是把 `BlendTable` 由 CPU 侧用软件同一个
   `TVPInitUnivTransBlendTable` 生成后上传成 R8 256x1 纹理——首版在着色器里
   用整数公式重算，虽形式上等价，但 `phase`/`vague` 的取值时序可能与软件不同
   （软件只在写 phase 时重算表，写 vague 不重算），这是首要怀疑点。
2. 先只做 `UnivTransBlend`（`_c`）一个名字，用 oracle 单测锁死后再扩到 `_d`/`_a`
   ——三者的 alpha 处理不同，不能共用一条路径。
3. 调试顺序：先用 1x1 纹理、rule 固定为 0/128/255 三个值，打印硬件与 oracle
   的中间量（opa、s1、s2、out），确认 opa 是否取到同一个值。

教训：`gpu-impl` 的原版实现（工作树里那份 123 行、区分 `_c`/`_d`/`_a` 的版本）
比这份更接近正确，但它与已提交的 `SdlGpu.cpp` 接口不匹配（调用了不存在的
`Device::UnivTrans`），并发写入同一批文件导致两者被混在一起。**同一批热点文件
只能有一个写入者**这条计划约束必须遵守。