# 文字合成上 GPU：实现落点与逐像素验收（过程记录）

Status: proposed

正文见 [字形图集与算子接管设计](2026-12-08-glyph-atlas-gpu.md)；本文件记录方案 A 落地到
HEAD 的进度、接缝核对结果与验收工具，避免把这些过程细节塞回设计正文。

## 方案 A 在当前 HEAD 的落点

| 项 | 状态 |
|---|---|
| 栅格化 | 仍在 CPU（`TVPFontCache` + FreeType），`InternalBlendText` 每字形一张 `Gray` 纹理后走 `OperateRect` |
| 文字算子接管 | **未落地**：`SdlGpuRenderManager::OperateRect` 里还没有 `ApplyColorMap`/`_d`/`_a`/`RemoveOpacity`/`AlphaBlend_a` 的接管点 |
| `Gray` 源的 GPU 镜像 | **未落地**：`Wrap()` 仍只包装 `RGBA`（其余格式直接返回软件纹理），`Texture::Update` 也只接受 `RGBA` |
| 每字形上传去重与缓存回收 | 归 t12 的 R8 镜像：缓存必须按**内容**判定同一字形——`_CharacterTexture` 在更大的字形到来时会被 `Release` 后重建，按纹理指针做键会命中陈旧内容；回收按字节预算 LRU，并在设备 `Reset()` 时整清 |
| `FullColored` 字形（`numcolor > 256`） | 已在 `InternalBlendText` 里固定走软件合成，并在 `KRKR2_GPU_STATS` 下打印 `[gpu-fallback] text-glyph count=N`；判定与打印节奏在 `cpp/core/visual/TextComposeRoute.h`，单测 `tests/unit-tests/core/visual/text_compose_route_test.cpp` |
| 图集（B2） | 未做，等方案 A 落地并有测量数据后再议（见正文阶段表） |

## 接缝核对（对照设计正文逐条）

| 设计里的接缝 | 当前实现 | 结论 |
|---|---|---|
| `InternalBlendText` 每字形源纹理 | `_CharacterTexture`（Gray，单张共享）+ 每字形 `Update` | 成立，无需改 |
| `InternalDrawText` 的 `srect` 平移 | 未裁剪时 `srect = (0,0,BlackBoxX,BlackBoxY)`；裁剪只改 `srect`/`drect` | 图集才需要平移；方案 A 不需要 |
| `TVPClearFontCache` 钩子 | `TVPClearFontCache()` 清 CPU 字形缓存，不动 `_CharacterTexture` | 图集才需要；方案 A 下 `_CharacterTexture` 只是草稿缓冲 |
| `CharacterData.Identity` | 不加新字段 | 方案 A 不需要（内容去重放在 t12 的 GPU 缓存里） |
| `OperateRect` 前的接管点 | 已有 `TryGpuFill`/`TryGpuCopy`/`TryGpuAlphaD`，无写字的 | 待 t12/t3 加，位置就是这三个之后、`soft->OperateRect` 之前 |
| `Wrap`/`Texture::Update` 的 R8 缺口 | 两者都只处理 RGBA | 未修，归 t12 |

## 既有缺陷：左裁剪字形的列偏移（已修）

`InternalBlendText` 取源行指针时原本是 `bp = data->GetData() + pitch * srect.top`，
**漏了 `+ srect.left`**，而宽度用的是裁剪后的 `drect.right - drect.left`：左边界被裁剪的字形会把
字形最左那几列画到裁剪边界上，视觉上整体右移 `srect.left` 像素；右边界裁剪不受影响。两个后端读
同一份灰度字节，所以跨后端对拍看不出来。

修法：快速路径的 `bp` 补上 `srect.left`；常规路径改成上传**整字形**、把裁剪交给源矩形 `srect`
（指针留在 (0,0)）。后者还消除了一个隐患：旧实现按裁剪后宽度建纹理，`Update` 的
`min(pitch, dstPitch)` 拷贝在 `srect.left + align4(w) > pitch` 时会在最后一行读到行尾之外。

回归：`tools/game-smoke/repros/glyph_clip_repro.py` + `fixtures/text-clip`（ctest
`glyph-clip-runtime`）在同一帧画"未裁剪/被裁剪"两行再逐列比对——修复前 23 列不一致
（首个差异 (70,20)），修复后 0 列。`games/tslm` 的两个 checkpoint 哈希不变（`600f7ffe…`、
`8608802e…`，13/13 步通过），因为游戏对话文本没有被左裁剪，golden 无需重采。

## 快速路径（ltAlpha + 硬件后端）在当前树里不可达

`InternalBlendText` 的快速路径条件是 `fastGPURoute && bmAlphaOnAlpha && opa > 0`，而
`fastGPURoute = !TVPIsSoftwareRenderManager() && !ogl_accurate_render`。`hardware` 管理器在
`IsSoftware()` 里转发给软件管理器（`SdlGpuRenderManager.cpp` 的 `IsSoftware() { return soft->IsSoftware(); }`），
于是 `TVPIsSoftwareRenderManager()` 恒为真、`fastGPURoute` 恒为假——`_CharacterTextureRGBA` + `AlphaBlend_a`
那条分支（含 t15 修的同一个 `bp` 偏移）不会执行。实测：`--set=renderer=hardware` + ltAlpha 图层 + opa=255
时日志只有 `[gpu] 接管 ApplyColorMap_d`，没有 `[text] fast-path` 命中行；alpha 图层实际走的是慢路径的
`_d` 变体。要用合成帧直接覆盖这条分支，得先改这个门（SdlGpu 或 RenderManager），不在文字任务范围内。
`tools/game-smoke/repros/text_clip_alpha_repro.py` 覆盖的是实际在跑的 alpha 图层路径；快速路径目前只有
防御性修复，没有可执行证据。

## 逐像素验收工具

`tools/trace/text_parity.py`：无头 JSON-RPC 跑同一段对话脚本（等 `start` 图层 → 点开 → 每按一次
`return` 推进若干帧 → 截图），两端各截同索引样本，只比文字区域，判据是
`max_delta <= 1` 且差值超过 1 的像素数为 0；另外要求两端样本帧序号相同、区域非空白、
硬件侧 stderr 出现 `[gpu] 接管` 的文字算子名。缺任意一条都退出 1，`--allow-no-takeover` 只用于采基线。

首次基线（debug 构建、`--env KRKR2_GPU_COPY=1`、4 个样本）：文字区域 `max_delta=1`、超阈 0，
接管算子只有 `AlphaBlend/Copy/CopyColor/FillARGB`——文字仍在软件合成，所以工具在严格要求下退出 1，
这正是 t12 落地前应有的结论。

纯逻辑（区域解析、差值统计、接管识别、判定分支）由 `tests/python/game-smoke/test_text_parity.py`
覆盖，不需要引擎。
