# UnivTransBlend / warp 预乘 alpha：过程记录（首版失败与残差定位）

Status: implemented

[正文与现状](2026-12-12-univtrans-gpu-analysis.md)的过程记录：G2 首版失败、G4b 的门与
G4c 的残差定位。结论已进正文，本页保留当时的数字与调试路径。

## 2026-12-12 首版实现失败记录（已 revert）

首版 GPU 实现（提交 `85f53119`，已用 `97adaf3e` revert）包含了着色器内计算 BlendTable、
三采样器与 `TryGpuUnivTrans`。用 tvpgl 的 `TVPUnivTransBlend` 做 oracle 逐字节比对后，
**硬件结果与软件/oracle 相差 236 级**（`max_delta=236`），说明像素语义没有对齐。已确认不是
绑定顺序问题（生成的 MSL 签名已核对并修正）。

因此该实现**不可信**，已整体撤销，引擎回到软件回退。重做时的三条要点都成立：表由 CPU 用
软件同一个 `TVPInitUnivTransBlendTable` 生成后上传（不在着色器里重算——`phase`/`vague` 的
取值时序才是首要怀疑点）；先只做 `UnivTransBlend`（`_c`）再扩 `_d`/`_a`；先用 1x1 纹理、
rule 固定 0/128/255 打印中间量（opa、s1、s2、out）。

教训：`gpu-impl` 那份 123 行、区分 `_c`/`_d`/`_a` 的原版实现比首版更接近正确，但它与已提交的
`SdlGpu.cpp` 接口不匹配（调用了不存在的 `Device::UnivTrans`），并发写同一批文件导致两者被混在
一起。**同一批热点文件只能有一个写入者**这条计划约束必须遵守。

## 2026-12-12 G4b：PerspectiveAlphaBlend_a 的复刻结论与门（历史，已由 G4c 关闭）

G4 的 warp 顶点管线最初用固定管线复刻 `PerspectiveAlphaBlend_a`（color ONE/ONE、
alpha ONE/ONE_MINUS_SRC_ALPHA）。实测（imageops 夹具，两后端对拍）：

| 源 | 结果 |
|---|---|
| 不透明源 | 软件 (63,159,63) vs GPU (64,160,64) —— **差 1 级** |
| 半透明源 | 最多 192 级 / 36% 像素 |

差 1 的原因：软件这条链带 **TVPMulColor 的 ×fac>>8 逐字节截断**（`tvpgl.h` 的
`alpha_and_color_to_additive_alpha` → `mul_color`），不透明源也要掉 1 级；固定管线按 ÷255 算，
截断复刻不了。当时按第一步的门整条 `_a` 合成在 warp 路径上回退（记 `WarpAlpha`），
imageops 夹具两后端因此恢复 `max_delta=0`。

第二步（着色器精确版）的两次失败：首次 `max_delta=254`，原因是 `packOf()` 把已经是 0..255 的
字节值又乘了一次 255；改成 `packBytes()` 后降到 64，第一个差异像素在四边形外（软件 63、
着色器 127，多出一个 64 的源项）。按"没到 0 差就保留门"的口径没有放回近似版。

## 2026-12-12 G4c：逐位复刻的两个真问题（门已撤）

`shaders/gpu_warp.frag` 新增第二个采样器（目标快照）与预乘 alpha 合成分支，逐行复刻
`tvpgl.h` 的 `mul_color`/`alpha_to_additive_alpha` 与 `gl/blend_util_func.h` 的
`premulalpha_blend_a_a_func`：源先按 `(sa*opa)>>8` 缩 alpha → `×sa>>8` 截断预乘 → 目标按
`(1-sa)` 参与并饱和加算 → 目标 alpha 走 `da+sa-(da*sa>>8)` 再减 `da>>8` 的修正。
源采样值全程保持 0..255 整数（`fetchTexel` 返回 `uvec4`，双线性四个乘积与和都在 2^24 以内），
最后用 `packBytes` 只做移位拼接。

两个真问题都不是"槽序/采样器边界"：

1. 1x1 源 + 1x1 clip 的单像素调试图实测硬件与公式逐值一致（含四边形外"源越界→0"）：

   | 点 | si | da' | rgb | out |
   |---|---|---|---|---|
   | 四边形内（源 BGRA=60,40,20,160；目标 200,150,100,128；opa=255） | `0xA00C1925` | 208 | `0x0031506F` | `0xD031506F` |
   | 同上、opa=128 | `0x50060C12` | 168 | `0x00724A9A` | `0xA84A729A` |
   | 四边形外（同一目标，源采样越界） | `0x0` | 128 | `0x006395C7` | `0x806395C7` |

2. **rcclip 原点被减了两次**（`BuildWarpCorners`）：映射是在绝对目标点上构造的，软件又对自己的
   相对索引求值，两者抵消；顶点只要减半像素。旧代码减 `origin+0.5`，于是任何
   `rcclip.left/top != 0` 的 warp 都整块错位 origin。所有既有 warp 用例都用
   `rcclip=(0,0,w,h)`，所以从未暴露；插件 `perspectiveCopy` 把 rcclip 设成目标四边形外接矩形
   （imageops 夹具是 `(8,8)-(80,80)`），那块面板就整块按 8px 错位取样、25% 像素不同、
   `max_delta=255`。

### 实测（Windows 11 / Vulkan / GTX 1650，Debug）

- `sdlgpu_tests` 105 用例 / 9215 断言全绿（1 SKIP）；`ctest -R 'warp|Perspective|sdlgpu_single_process'`
  14/14（含 6 个随机种子）。
- 关键用例：`PerspectiveAlphaBlend_a composites the software formula on the GPU`（接管且三点逐值
  一致）、`warp PerspectiveAlphaBlend_a is byte exact on the fixture panel`（夹具面板 vs 软件
  `max_delta=0`）、`warp quads honour a non-zero rcclip origin`（修原点前 Copy `254`、合成 `193`，
  修后都是 0）。
- 引擎级 imageops 夹具（同一个 exe 两后端各跑一遍）：`imageops.bmp` 逐字节相同，
  sha256 `395f5bb1…d711d`、`differing_bytes=0 max_delta=0`（整幅 384x192）。
- 当时回退汇总 `total=7 scale=1 flip=1 freeGeom=3 warpAlpha=2`，`warpAlpha methods: AlphaBlend=2`。
