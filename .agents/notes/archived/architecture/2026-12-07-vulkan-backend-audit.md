# Vulkan 路线审计：原生、抽象库与 macOS 兼容性

Status: archived（历史路线评估；SDL_GPU 方案已落地并成为唯一后端）

> 2026-12-15：SDL_GPU（Vulkan/Metal）已成为唯一渲染后端并完成 GPU-only 迁移，本文只作选型历史。

配套历史记录：[SDL_GPU 渲染后端](../../archived/architecture/2026-12-07-sdl-gpu-backend.md)。本文只回答"如果走 Vulkan，
该用原生还是抽象库，macOS 怎么办"。

## 结论

原生 Vulkan 对四平台是净负担：macOS 上它不存在，只能靠 MoltenVK 翻译，而本机 vcpkg
没有 MoltenVK port。抽象库里 **bgfx** 与 **SDL_GPU** 最贴合本项目——前者自带跨后端着色器
工具链，正好补上 SDL_GPU 的最大短板；后者已随宿主存在、零新增依赖。

如果"少写代码"优先，选 SDL_GPU；如果"着色器只写一份"优先，选 bgfx。原生 Vulkan 只在
放弃 macOS 或愿意自建 MoltenVK 打包时才合理。

## 本项目特有约束

| 约束 | 影响 |
|---|---|
| 32 种混合、20 种插值 | 固定管线只能覆盖一部分，其余必须写着色器，因此**着色器工具链是选型关键** |
| `BeginStencil` / `EndStencil` | 抽象库必须暴露模板状态，否则要绕路 |
| 脚本与插件直接读写扫描线 | 后端必须保留 CPU 像素路径或提供读回 |
| 四平台：Windows/Linux/macOS/Android | macOS 只能 Metal；Windows 上 D3D12 与 Vulkan 二选一 |
| C++17 + SDL3 宿主 | 引入的库必须能在 vcpkg 里编，且不要求 C++20 |

## 候选与本地可得性（已核实）

`VCPKG_ROOT` 下的 port 状态：

| 候选 | vcpkg port | 版本 | 备注 |
|---|---|---|---|
| 原生 Vulkan | `vulkan-headers` / `vulkan-loader` | 1.4.350.0 | 可用 |
| Vulkan 验证/工具 | `vulkan-validationlayers` / `vulkan-tools` / `spirv-*` | — | 可用 |
| MoltenVK | **无** | — | macOS 需要，只能自建 overlay port 或随包分发 |
| SDL_GPU | `sdl3`（仓库已有 overlay，版本 3.4.8） | 3.4.8 | **`vulkan` feature 已定义，未启用** |
| SDL 着色器交叉编译 | `sdl3-shadercross` | 3.0.0-preview2 | 可用，依赖 `directx-dxc` + `spirv-cross` |
| bgfx | `bgfx` | 1.129.8940-496 | 可用 |
| sokol_gfx | `sokol` | 2023-10-07（commit d98c8b9） | 可用，port 停留在 2023 年 |
| Dawn (WebGPU) | `dawn` | 20260410.140140 | 可用 |
| Diligent Engine | 无 | — | 需自建 port |
| wgpu-native | 无 | — | 需自建 port |

更正前一份提案的一处说法：`sdl3-shadercross` **在** vcpkg 里，我此前说"不在"是错的；
仓库 overlay 的 sdl3 也已经定义 `vulkan` feature，启用只是改一行。

## 逐项审计

### 原生 Vulkan

- 优点：完全控制混合/模板/读回；API 长期稳定；RenderDoc、validation layer 生态成熟；
  不引入任何中间层，调试时栈最浅。
- 缺点：swapchain、内存分配、描述符、同步、管线缓存全部自写，代码量是 SDL_GPU 方案的
  5–10 倍；Windows 上要么放弃 D3D12 要么再写一套；Android 还要处理 surface 生命周期。
- 着色器：只收 SPIR-V，需要 glslang/spirv-cross 在构建期生成。
- 估算：单人 8–12 周，且只覆盖 Windows/Linux/Android。

### macOS：Vulkan 的实际形态

macOS 没有原生 Vulkan 驱动，只能：

1. **MoltenVK**：把 Vulkan 调用翻译到 Metal。消费 SPIR-V（内部用 SPIRV-Cross 生成 MSL），
   所以着色器侧可以只维护 SPIR-V 一份。代价是翻译层开销、Vulkan 特性子集限制，
   以及**必须自己解决分发**——本机 vcpkg 没有 port，需要自建 overlay 或把
   `libMoltenVK.dylib` + ICD manifest 塞进 app bundle。
2. **直接写 Metal**：等于放弃"一套代码"，macOS 变成第二条实现路径。

对比之下，SDL_GPU / bgfx / sokol / Dawn 在 macOS 上直接出 Metal，不需要 MoltenVK。
这是抽象库相对原生 Vulkan 的最大结构性优势。

### bgfx

- 优点：自带 `shaderc`，一份 GLSL 风格着色器编译到 SPIRV/DX11/Metal/GLSL，**直接解决
  着色器交付问题**；跨平台后端成熟（Vulkan/Metal/D3D11/D3D12/GL）；port 版本较新。
- 缺点：状态机模型与现有 `iTVPRenderManager` 差异较大，需要适配层；模板支持是后加的，
  需在 spike 中确认能否满足 `BeginStencil`；固定管线混合仍是标准因子，14 种 Photoshop
  模式依旧要着色器；库本身偏"3D 游戏渲染器"，2D 合成要用它的 view/state 模型绕。
- 估算：4–6 周。

### sokol_gfx

- 优点：单头文件、约 5k 行、极易集成；`sokol-shdc` 一份着色器编到多后端；
  Vulkan/Metal/D3D11/GL/WebGPU 全覆盖。
- 缺点：vcpkg port 停在 2023 年，需要自己跟进上游；功能刻意最小化，混合与模板的表达力
  比 bgfx 更窄；没有渲染图/资源管理，32 种混合的管线缓存要自己搭。
- 估算：3–5 周，但功能缺口风险最高。

### Dawn（WebGPU）

- 优点：现代 API，Vulkan/Metal/D3D12 后端；WGSL 单一着色器源，由 Tint 在管线创建时
  编译到各后端，着色器交付问题解决得最干净；port 版本很新（2026-04）。
- 缺点：依赖体积大、API 变动频繁；WebGPU 的固定管线混合与 SDL_GPU 同级（同样只有
  标准因子 + ADD/SUB/MIN/MAX），14 种 Photoshop 模式仍要着色器；把一个 Web 标准运行时
  引入桌面引擎，长期维护成本不低。
- 估算：5–8 周。

### SDL_GPU（基线）

- 优点：已在宿主里，零新增依赖，窗口/设备/swapchain 与现有生命周期同源；模板与读回能力
  齐全；`TextureFrame` 已是 variant，扩展成本低。
- 缺点：只收各后端字节码，需 shadercross 或离线工具链；采样器只有 NEAREST/LINEAR。
- 估算：6–8 周。

## 对比矩阵

| 维度 | 原生 Vulkan | bgfx | sokol | Dawn | SDL_GPU |
|---|---|---|---|---|---|
| 四平台一套代码 | 否（macOS 需 MoltenVK） | 是 | 是 | 是 | 是 |
| macOS 原生 Metal | 否 | 是 | 是 | 是 | 是 |
| 着色器单一源 | SPIR-V | 是 | 是 | WGSL | 需 shadercross |
| 模板支持 | 完整 | 需确认 | 需确认 | 有 | 完整 |
| 混合表达力 | 完整 | 固定管线 | 固定管线 | 固定管线 | 固定管线 |
| 新增依赖 | loader+工具链 | bgfx+shaderc | 头文件 | Dawn（大） | 无 |
| 与现有代码契合 | 低 | 中 | 中 | 低 | 高 |
| 调试生态 | 最好 | 好 | 一般 | 一般 | 一般 |
| 估算 | 8–12 周 | 4–6 周 | 3–5 周 | 5–8 周 | 6–8 周 |

## 推荐

1. **默认走 SDL_GPU**：宿主、窗口、呈现层已经就位，`sdl3-shadercross` 补上着色器短板，
   sdl3 的 `vulkan` feature 改一行即可启用。
2. **bgfx 作为并列备选**：如果 spike 发现 shadercross 的运行时开销或 preview 状态不可接受，
   bgfx 的 `shaderc` 是更成熟的离线方案，代价是适配层。
3. **原生 Vulkan 暂不推荐**：唯一优势是控制力，但 macOS 要自建 MoltenVK 分发，
   Windows 还要决定是否放弃 D3D12，四平台成本翻倍。

## 未验证项

- 各抽象库对本项目 32 种混合/20 种插值的实际表达力，需逐项 spike。
- sokol 与 bgfx 的模板状态能否满足 `BeginStencil` 的具体用法。
- MoltenVK 的 Vulkan 特性子集是否覆盖本项目所需（未安装，无法本机验证）。
- 各库的当前维护状态：本文只用 vcpkg port 版本作代理，未做上游活跃度核实（搜索服务不可用）。
