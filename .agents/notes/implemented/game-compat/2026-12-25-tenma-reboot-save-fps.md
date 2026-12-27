# 天使☆騒々 RE-BOOT! 存档与 FPS 叠加层修复

Status: implemented

## 问题与定位

Windows Debug 在 `<GAME_ROOT>` 运行「天使☆騒々 RE-BOOT!」：

1. 退出时 `mainwindow.tjs` 的 `saveSystemVariables失敗 : Member "saveDataPack" does not exist`，
   触发点在 `sysscn/voicemode.tjs` 的 `(function) store`（目标 `savedata/datavc.ksd`）。
   `PackinOne.dll` 目前只加载子模块名，缺少原插件的 `Scripts.saveDataPack`、`loadDataPack`、
   `makeDataPackDigest`、`makeDataPackThumb` 与 `Storages.saveOctet`/`loadOctet`。
   启动脚本 `WARGBM.tjs` 在没有原生成员时把 `Scripts.loadDataPack` 设成
   `Dictionary.loadStruct`、把 `Scripts.makeDataPackThumb` 设成返回 void 的桩；实测
   `BookMarkIO_DataPack` 调 `makeDataPackThumb(layer, "jpg", void, void)` 后拿到 void，
   因此存档缺少缩略图。
2. `SdlHost.cpp` 的 `TickFps` 在 `Present()` 里先于 `Live()` 判定运行。窗口关闭时
   `InvalidateClose()` 先清 `native` 并在 `ShutdownGpu()` 销毁 `gpuFps`（renderer/surface
   置空），同一主循环随后仍对已关闭窗口调 `Present()`；`rates.Sample` 到 500 ms 后调用
   `gpuFps.Render()` 返回 false，日志只剩空的 `FPS overlay update failed: `（`SDL_GetError()`
   为空，因为不是 SDL 调用失败，而是对象已销毁）。
3. 真实存读档界面的 `uiqconfpop.tjs onUiloaded`（悬停 QuickMenu 的 SAVE 时进入）调用
   `Layer.copyRect`，源与目标都是 8bpp Gray 的 `HybridTexture`（`rctar=(283,0,721,312)`、
   `rcsrc=(0,0,438,312)`）。`SdlGpuRenderManager::TryGpuCopy` 只接受 RGBA 双纹理，记
   `NotHybrid` 后由 GPU 唯一后端抛出 `refusing CPU composition`，存档界面打不开（原
   `games-local` 日志 2026-12-19 已出现同类报错）。

## 修复

> 后续：存档容器已在 [PackinOne 存档数据包兼容](2026-12-27-packinone-tjs-datapack.md) 中
> 改为原版 `TJS/ns0`/`TJS/4s0` + JPEG APP11/PNG `tjSs`；本文下面的 `KBAD100` 写入
> 说明只保留为当时实现记录，当前 `KBAD100` 仅用于 `.pbd` 与旧预览存档读取回退。

- `cpp/plugins/packinone.cpp`：实现上述 PackinOne 接口。数据包使用引擎自有的
  `tTJSBinarySerializer`（`KBAD100`，等价于 `Dictionary.saveStruct` 的二进制模式）写入；
  可选的第 4 参数 Octet 作为缩略图前缀；`loadDataPack` 搜索 `KBAD100` 跳过图片前缀并反序列化。
  `makeDataPackThumb` 用 `TVPSaveImage` 把 Layer 主图编码为 JPEG/PNG Octet。
  `Storages.saveOctet/loadOctet` 通过 `TVPCreateStream` 读写原始字节。
  `loadDataPack` 与 `makeDataPackThumb` 安装为不可被脚本赋值覆盖的成员，避免 `WARGBM.tjs`
  的兼容桩覆盖原生实现。`makeDataPackDigest` 为参数混合的 16 个十六进制字符 FNV-1a 摘要。
  仅参考用户提供的 krkrsdl3 `plugins/PackinOne.cpp`（c774f5e）的行为；该仓库为
  GPL-3.0-or-later，本实现未复制其代码，全部使用本仓库 TJS/图像接口重写。
- `cpp/core/host/sdl3/SdlHost.cpp`：`Present()` 先判 `Live()`；`TickFps()` 再判窗口存活及
  `gpuFps.renderer`/`surface` 是否已创建，已关闭或初始化失败的窗口不再进入叠加层渲染。
- `cpp/core/visual/backend/sdlgpu/SdlGpuRenderManager.cpp`：`TryGpuCopy` 接管同格式、1:1、
  非翻转的 Gray→Gray `Copy`，经 `gpu->CopyRect` 走 R8→R8 的 `CopyRegion`（保留覆盖率字节），
  并按目标矩形标脏、记 `MarkGpuDrawRect`/`NoteTakeover`；其他 Gray 合成仍走各自路径。

## 验证证据

- 构建：MSVC x64 `vcvars64.bat` 环境执行 `cmake --build --preset windows-debug --target krkr2`，成功。
- 真实游戏无头步骤（干净副本，seed 0）：
  `python tests/smoke/core/run_game.py tenma-reboot --source games-local/天使骚骚 --engine out/windows/debug/bin/krkr2/krkr2.exe --fresh --output-dir out/tenma-clean1`
  25/25 步通过。截图 `opening-scene`（正篇房间）、`save-confirm`（确认框）、`saved-slot`
  （存档列表出现缩略图/标题/日期）；`data_0001_01.jpg` 40676 字节，头部为 JPEG
  (`ff d8 ff e0 ... JFIF`)，`KBAD100` 在偏移 2879；两个 eval 返回 `1` 与 `"Object"`。
  日志无 `saveDataPack`/`refusing CPU composition` 报错，只有预热已有的 `mixinclass.tjs missing`
  与缺失可选插件日志。
- 真实窗口带 `--show-fps --frames 3000` 运行（私有副本）：日志无 `FPS overlay` 错误，
  末尾正常出现一次 `[gpu] shared SDL_GPUDevice destroyed (created=1)`；之前复现的
  `FPS overlay update failed: ` 不再出现。
- 单元测试：`tests/unit/core/visual/backend/sdlgpu/f1_coverage_test.cpp` 新增
  `Gray (R8) 1:1 Copy takes over on the GPU`（局部带偏移复制逐字节等于源、无 notHybrid
  回退）；`ctest --test-dir out/windows/debug -R 'Gray \(R8\) 1:1 Copy|Gray \(R8\) targets'`
  2/2 通过；相关 GPU 既有回归 10/10 通过。
- 复跑：`python tests/smoke/core/run_steps.py tenma-reboot --engine out/windows/debug/bin/krkr2/krkr2.exe --game-root <copy> --purge-savedata --output-dir <new>`（副本由 run_game 建立，可重复）。
