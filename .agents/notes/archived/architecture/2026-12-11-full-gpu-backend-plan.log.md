# 完全 GPU 后端：过程记录、环境事实与逐条证据

Status: proposed

[总计划](2026-12-11-full-gpu-backend-plan.md)的过程记录。正文只留现状、决定与入口，
本页放会过期的数字、一次性的环境事实与"复跑怎么跑"。默认不加载，追溯时读。

## 一、G0 基线：7 条会让后续判据失效的事实（2026-12-12）

证据在 `out/g0-baseline/README.md`，快照 `f3030206`（`krkr2.exe` sha256 `83D6607C…`）。

1. `KRKR2_SDLGPU_SHADERS` **不是 CMakeCache 项**：`cpp/core/environ/CMakeLists.txt` 只把它当
   `target_compile_definitions` 的宏。自证要读 `compile_commands.json` 的
   `-DKRKR2_SDLGPU_SHADERS=1`（当时 23 条）与生成头 `GpuShaders.h` 的
   `KRKR2_SDLGPU_SHADERS_AVAILABLE 1` + 非零 `SpirvSize`。按字面 grep CMakeCache 永远查不到。
2. **全新构建目录的第一次构建必失败**：两个独立目录都在 `Scanning CiallangRuntime.cpp` 处
   报 `tjsInterCodeGen.h(23): fatal error C1083: tjs.tab.hpp`（bison 生成排在其后），重跑即过。
   根因：`cpp/core/tjs2/CMakeLists.txt` 只给 `tjs2` 加了 `GENERATE_CPP_FILES` 依赖，
   `core_ciallang_bridge`（OBJECT 库）没有这条边。
3. **独立构建目录只隔离产物、不隔离源码**：`dev.ps1` 编的是活 worktree，期间他人未提交改动
   会让 `krkr2.exe` 变成半写坏镜像（`Start-Process` 报"%1 与你运行的 Windows 版本不兼容"）。
   基线只能用 rev 快照（`git worktree add out/g0-baseline/src-f3030206 f3030206`）。
4. 每个新构建目录都跑一次 vcpkg install，并被全局锁 `buildtrees/vcpkg-running.lock` 串行化
   （实测在锁上等过 6 分半）。绕法：复用同 triplet 的 `vcpkg_installed`
   （`-DVCPKG_INSTALLED_DIR=… -DVCPKG_MANIFEST_INSTALL=OFF`）。
5. `window_parity` 拿不到 `[gpu-fallback] summary`：它拿到帧后**杀进程**，而汇总是 atexit 打印。
   回退汇总只能用正常退出的 `run_steps` / 直接 `--frames` 运行取。
6. 本机默认枚举 3 个物理设备：Intel UHD 630 ×2（同一 iGPU、UUID 相同，Intel ICD 自己枚举两次）
   + GTX 1650。「取第一个设备」会落 iGPU；SDL3 3.4.8 按 rank 选（DISCRETE > INTEGRATED），
   实测落 GTX 1650。
7. 磁盘上存在未注册的软件 Vulkan（`vk_swiftshader_icd.json`）；`VK_ICD_FILENAMES` 指过去就
   变成 CPU 设备。另：`fixtures/imageops` 会往仓库树里写 `imageops-events.txt`/`imageops.bmp`。

## 二、G6 剩余项分析：压缩纹理上传是否强制全量解码（t32，只读）

**结论**：按"GPU 压缩格式（PVRTC/ETC2/BC/ASTC）直传"理解，这项**在本仓库不存在**——建议把
G6 行里的"压缩纹理上传不强制全量解码"划掉；唯一真实的"上传时解码"是 **CPU 侧的 LZ4/TLG5
存储容器**，解码粒度 16KB 块，t12 的子矩形增量上传已把解码限制在被覆盖的块内。

| 环节 | 位置 | 行为 |
|---|---|---|
| 图形加载入口 | `cpp/core/visual/GraphicsLoaderIntf.cpp:1920-1926` | 先试 `TVPInternalLoadTexture`，拿不到再 CPU 解码 |
| 直传封装 | 同文件 `:1788-1803` → `TVPLoadPVRv3` | — |
| PVRv3 直传 | `cpp/core/visual/LoadPVRv3.cpp:109-125` | `CreateTexture2D(src)`，返回 nullptr 就直接 nullptr |
| 硬件管理器 | `cpp/core/environ/sdl3/SdlGpuRenderManager.cpp:429-430` | `return Wrap(soft->CreateTexture2D(s));` —— 纯转发 |
| 软件管理器 | `cpp/core/visual/RenderManager.cpp:3206-3208` | `CreateTexture2D(tTJSBinaryStream*) { return nullptr; }` |

软件管理器返回 nullptr、硬件只是 `Wrap(nullptr)`，所以 `TVPInternalLoadTexture` **恒返回
nullptr**，每次都落到 CPU 解码：**没有任何路径把压缩格式的字节直接交给 GPU**。旁证：PVRTC/
ETC/ASTC 的实现文件仍在构建里，但全仓没有生产者调用它们的编码入口（`git grep -n
"TVPEncodePVRTC\|TVPEncodeETC\|imagepacker" -- cpp/` 只命中定义与自身 CMake 登记），是 OGL
渲染器时代的遗留。

真实存在的是 LZ4 分块（`RenderManager.cpp:616-663`，块高 `16384 / Pitch`）：整幅上传会解全部
块（不可避，GPU 不能采样 LZ4），子矩形上传只解被覆盖的块——后者正是 t12 已落地的那条路。

## 三、G4 repair-3：Perspective 快路径删除（原文保留）

`TryRectPerspective` 已整体删除：软件自己的矩形分支对四点布局 `(LT,RT,LB,RB)` 会用 `dstpt[2]`
（= 左下）当右下算出零宽矩形，`TVPIntersectRect` 失败后 `processed=false`，照样落到
`WarpPerspective`。也就是说**软件对透视四边形永远走 warp**，GPU 侧保留一条"轴对齐矩形"快路径
既不必要也必然与软件不同源。现在 `OperatePerspective` 无条件交给 `TryGpuWarpPerspective`
（1:1 与缩放都是）。方法名判断也从入口移进 `PrepareWarpQuad`：未知方法统一记 `FreeGeom`
（有单测断言增量），不再在入口静默 return。

## 四、口径更正（按发现顺序）

- **t3**：`KRKR2_SDLGPU_SHADERS` 是 `target_compile_definitions` 的宏，不是 CMakeCache 项（见 §一.1）；
  `window_parity` 的 capture 流程拿不到 `[gpu-fallback] summary`（见 §一.5）。
- **imageops 夹具**：`imageops_repro.py --capture` 在本仓库**必然超时**——引擎侧
  `UIContractDriver.cpp` 于 `34ec292` 删除，没有代码会写 `ui-driver-events.txt`/`ui-frame.png`。
  两后端比对改为**同一个 exe 各跑一遍**再逐字节比 BMP。
- **G7 的计数**：总计划旧行写"13 处调用点"，实测是 **17 个分支决策点 / 16 个读行 / 20 行非注释
  生产代码**；G7 落地后读行 **16 → 13**（去掉 `RenderManager.h:271`、`LayerIntf.cpp:64`、
  `layerExBase.hpp:167`）。到不了 12 的原因：再少一行只能动退出期回收（`!IsSoftware()` →
  `!IsSoftwareBackend()` 会改变行为，hardware 退出时开始回收延迟删除队列）或 9-patch（判据未定）。
  **G8 之后**插件侧只剩 `PlayerRenderInternal.cpp:841` 一处读（`[motion-stencil] isSoftware=`
  日志字段），引擎侧 4 处不变。
- **G7 遗留的 const 不对称**：`IsSoftware()`/`IsGpuComposited()`/`GetName()` 非 const，
  覆写在 sdl3 侧；这是已知瑕疵，值与本轮行为不变，保留现状。
- **呈现失效的正确口径**：不是"窗口缓存永不刷新"，而是"**捕获本身不标脏**，只有别的副作用
  标脏时才顺带刷新"。链路：`captureCanvas` → `NotifyCpuDirectWrite()`（混合纹理的写扫描线
  等价物）→ `targetLayer->Update(false)`（`cpp/core/visual/LayerIntf.cpp:6358`）。
- **夹具产物污染根因**：`System.exePath` 等于项目目录（`TVPGetAppPath` 取 `TVPProjectDir`），
  正确写法是 `System.dataPath`；`window_parity` 已改为运行时把场景复制到 per-run 目录。

## 五、字体栈变更时间线与文本哈希（t30/t38）

- WIN32 候选顺序改为 `msyh.ttf → msyh.ttc → simhei.ttf`（`cpp/core/visual/FontImpl.cpp`，
  `d6b04635`），默认 face 从黑体变微软雅黑，`Font.getList(0)` 从 1 项变 2 项
  （`Microsoft YaHei UI` / `Microsoft YaHei`）。
- tslm Windows 黄金值第二次重采：`a14bba9b…` → **`d66abe91…`**（整帧
  `323935136908875092`）；`hash_mac`（`8608802e…` / `4897082180839023005`）不动。
- 「字节哈希既跨平台不通用，也跨字体面不通用」：旧值不得当回归基线；跨字体面比较用
  `pixel_diff.py`。
- 已更新的写死文本像素哈希：`tslm-checkpoint11` note 的 `a14bba9b…` → `d66abe91…`；nekopara
  note 的 `8608802e…`/`a14bba9b…` 按平台与字体面改写；`docs/guides/game-testing.md` 与
  `tools/game-smoke/games/README.md` 的 savedata 示例按平台分列。glyph-atlas note 的
  text-clip `EB65E1F1…` 改为"不再写死该值"——它在字体栈变更前采的，且仓库里没有可复核的
  新值（`git log -S`/`git grep` 都查不到），按"找不到出处不写结论"处理。历史记录类 note 的
  旧哈希只加"引用时注明平台与字体面"。
- **无 Window 时 `new Font()` 段错误**（t39）：`TVPEnsureFontSystemInitialized()` 幂等、
  挂在 `TVPInitFontNames()` 末尾，失败打可诊断 critical。`LayerIntf.cpp` 的 belt-and-braces
  守卫未做（根因已消）。

## 六、工具与环境事实（会重复踩的）

- **`tools/trace/window_perf.py` 曾把子进程 cwd 设为 `--output-dir`**，导致相对的
  `--engine`/`--game` 解析失败、报告里全是 0.03 s 的假样本。已改为 `os.path.abspath`
  （`c943f7f7`）。**假性能数字比失败的运行更危险**：看到 0.03 s/帧先怀疑路径解析。
- `ctest -R` **大小写敏感**；`motionplayer_snapshot_tests` 未构建时选择集出现 `*_NOT_BUILT`
  占位（不是失败）。
- 并发构建偶尔留下 0 字节 `.obj` 且无编译错误输出（重跑即成）；`LNK1236 corrupt COFF`
  的根因是被杀死的构建留下的坏 `.obj`。
- Debug 整树增量构建以 PDB 链接为主，实测约 50 分钟。

## 七、性能量测（2026-12-13，同会话配对）

命令（`tools/trace/window_perf.py`，tslm、seed 固定、每轮 `--purge-savedata`、`--repeat 3`
取 min，报告含二进制 sha256 `402974c7…`）：

| 配置 | 400→600 wall ms/帧 | cpu ms/帧 | vs software |
|---|---|---|---|
| software | **17.690** | **5.312** | 1.00× |
| hardware `GPU_COPY=0`（默认） | 22.773 | 6.562 | 1.29× / 1.24× |
| hardware `GPU_COPY=1` | **24.924** | 6.719 | **1.41× / 1.26×** |

`--frames 30 --repeat 2` 的 `window_parity` 四组（blend-matrix 640×720、text-clip-alpha 480×260、
universal-transition 240×360、blend-matrix + `GPU_COPY=1`）全部 exit 0 PASS、`max_delta=0`、
超阈 0、repeat 同后端 0。判据口径与"为什么用斜率不用 wall 绝对值"见
[转正判定](2026-12-09-gpu-composite-flip-decision.md)。

## 八、复跑

```sh
# 设备自证
python tools/trace/vulkan_device_probe.py --require-hardware
# 合成/呈现对拍（每次把场景复制到 per-run 目录）
python tools/trace/window_parity.py --engine <krkr2> --game <夹具> \
    --output-dir out/t17/parity/<夹具> --frames 30 --repeat 2
# 回退汇总 + 传输统计（正常退出才打印）
KRKR2_GPU_COPY=1 KRKR2_GPU_STATS=1 <krkr2> --game <副本> --headless --frames 600
# 性能（只认斜率；先确认报告里的 engine 路径能被解析）
python tools/trace/window_perf.py --engine <krkr2> --game <副本> \
    --output-dir out/t17/perf --frames 400 600 --repeat 3
# 覆盖矩阵与测试
python tools/trace/scene_matrix.py --check
ctest --test-dir <构建目录> -R 'sdlgpu|glyph|text' --output-on-failure --no-tests=error
```
