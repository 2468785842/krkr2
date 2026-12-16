# sdlgpu_tests 单进程随机顺序访问违例：Vulkan loader 被提前卸载

Status: implemented

## 现象

`sdlgpu_tests` 按例一进程（`catch_discover_tests`）全部通过，但整套用例放进同一进程按
随机顺序运行时，在部分种子下以访问违例退出（Windows 上是 `0xC0000005`，
`-1073741819`）。2026-12-12 实测 seed 4/5/7/8/12 必现，seed 20261209 起初通过、
随后也会复现——崩溃带时序/状态依赖，不是严格确定性。

崩溃点通常落在 `ManagerFixture` 的 `GetRenderMethod(...)` 返回空之后的解引用，或后续
任何一次 GPU 调用（`Texture::Upload` → `CreateTexture` → `AcquireCommandBuffer`）。

## 根因

SDL 的 `SDL_VideoQuit()` 在 `SDL_INIT_VIDEO` 引用计数归零时会执行
`Vulkan_UnloadLibrary`，卸载 `vulkan-1.dll`。而 `krkr::sdl::gpu` 的共享
`SDL_GPUDevice` 按设计活到进程结束（`SdlGpu.cpp` 的 `SharedDeviceHolder` 故意不析构）。
测试夹具 `VideoSubsystem` 每个用例结束都 `SDL_QuitSubSystem(SDL_INIT_VIDEO)`，于是：

1. 用例 A 创建共享设备，拿到 Vulkan 函数指针；
2. 用例 A 结束，VIDEO 引用计数归零 → `SDL_VideoQuit()` 卸载 loader；
3. 用例 B 复用仍存活的设备，`vk*` 指针指向已卸载的库 → 访问违例。

这解释了"顺序依赖"：只有当两个真正用到 GPU 的用例之间引用计数刚好归零时才会崩。

## 修复

`AcquireSharedDevice()` 在创建设备后由 GPU 模块自己持有一个 `SDL_INIT_VIDEO` 引用
（`SharedDeviceHolder::videoPinned`），`ResetSharedDevice()` 销毁设备后再释放。这样调用方
把 VIDEO 引用退到 0 也不会触发 `SDL_VideoQuit()`，loader 与设备同寿命。

选择这个修法而不是改测试夹具，因为这是**产品隐患**：窗口宿主退出、headless 与窗口先后
运行等路径同样可能让 VIDEO 引用归零而设备仍在用。

## 验证

Windows x64 Release、Vulkan、`out/windows/team-gpu`：

- 单进程随机顺序六个种子（20261209/4/5/7/8/12）全部通过：`87 cases | 86 passed | 1 skipped`，
  退出码 0（修复前 12 个种子里 5 个访问违例）。
- `tests/unit/core/visual/backend/sdlgpu/CMakeLists.txt` 把回归口径固化为六条
  `sdlgpu_single_process*` ctest 条目。
- 未验证：非 Windows 平台；Android/Linux 的 INFO 子系统生命周期未实测。