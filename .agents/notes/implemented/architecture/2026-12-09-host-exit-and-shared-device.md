# macOS 宿主退出路径与共享 SDL_GPUDevice 的销毁点

Status: implemented

引擎合成与窗口呈现共用一台 `SDL_GPUDevice` 之后，设备的销毁点一度挂在宿主
`Run()` 尾部。实测该尾部在 macOS 桌面退出路径上**从不执行**，因此"设备已显式销毁"
曾经是一个从未跑过的分支。本文记录证据、最终决定（GPU 模块内的 at-exit 钩子）
与仍未验证的边界；当前行为说明见
[纹理呈现 § 共享设备与多窗口](../../../../docs/subsystems/render-presentation.md#共享设备与多窗口)。

## 现象与证据

`System.exit()` 与"关掉最后一个窗口"都会在帧更新内部直接结束进程：

```
tTVPApplication::Run()                      cpp/core/host/app/Application.cpp
  → TVPSystemUninit()                       cpp/core/system/SysInitIntf.cpp
  → TVPExitApplication(code)                cpp/core/host/app/Application.cpp
  → exit(code)                              cpp/core/host/platform/Platform_macos.mm
```

`TVPUpdateEngineFrame()` 会调用 `Application->Run()`，所以 `krkr::sdl::Run()` 的
循环之后再也不会被返回。用临时 `fprintf` 在 `Window::InvalidateClose()` 与
`krkr::sdl::Run()` 尾部同时打点（dirty working tree，构建目录 `out/macos/team-present`，
脚本 `win.close()` 关闭最后一个窗口）：`InvalidateClose` 的日志出现，尾部的日志
一次都没有。`System.exit()` 路径同样只有前者。

对照之下，headless 以 `--frames` 计数结束时尾部**确实**执行：在 at-exit 钩子加入
之前（那时唯一的销毁点就是尾部）跑 tslm 13 步，`created` / `destroyed` 两行成对，
说明这一路径真的走到了尾部。`--rpc=stdio` 控制模式读到 stdin EOF 后走的是同一段
收尾（`TVPSystemUninit()` 之后同一段尾部代码），加入钩子后实测也是成对一行、没有
重复销毁日志；"尾部代码行本身执行"在控制模式下没有单独打点验证。
Android 的 `SDL_EVENT_TERMINATING`（`session->ending`）与异常提前抛出这两条路径
按代码推断也会走到尾部，未在真机或故障注入下验证。

## 决定：销毁点放在 GPU 模块的 at-exit 钩子

`AcquireSharedDevice()` 首次创建成功后登记
`TVPAddAtExitHandler(TVP_ATEXIT_PRI_CLEANUP, ResetSharedDeviceAtExit)`
（`cpp/core/visual/backend/sdlgpu/SdlGpu.cpp`）。选 at-exit 而不是让宿主显式调用：

- 创建与销毁在同一个模块里闭环，新增宿主不会出现"忘了调"的漏点；
- 引擎的退出方式不止一种（`System.exit`、关窗、异常、Android 生命周期），
  宿主逐个枚举必然漏掉当前这种"在帧更新里 exit()"的路径；
- `TVPSystemUninit()` 是所有退出路径的汇合点，且它对重复调用有幂等保护。

优先级为什么是 `TVP_ATEXIT_PRI_CLEANUP`（10000）：`TVPSystemUninit()` 的顺序是
`TVPBeforeSystemUninit → TVPUninitTVPGL → TVPUninitScriptEngine →
TVPAfterSystemUninit → TVPCauseAtExit()`，而 `TVPCauseAtExit()` 按
`std::sort` 的**升序**遍历（10 PREPARE → 100 SHUTDOWN → 1000 RELEASE → 10000 CLEANUP）。
取最大值因此排在最后：脚本引擎已经收掉窗口对象（`InvalidateClose` →
`SDL_ReleaseWindowFromGPUDevice`）与纹理，`ResetSharedDevice()` 再去
`SDL_WaitForGPUIdle` 并销毁句柄才不会撞上仍然 claim 着的窗口。
`Device::Reset()` 自身先等 GPU 空闲，重复调用是空操作。

## 两处宿主 `Run()` 尾部的调用是兜底

`krkr::sdl::Run()` 与 `krkr::headless::Run()` 结尾仍各调用一次
`ResetSharedDevice()`。当前实测不会产生第二次销毁日志：真正的销毁点已经在
`TVPSystemUninit()` 的 at-exit 链里跑过，后面的调用发现设备已失效就直接返回。
保留它们的理由是"宿主自己的收尾读起来是完整的"，以及 `TVPSystemUninit()` 被外部
提前调用、异常提前抛出这类极端顺序。**删掉它们不改变行为**，不是 bug——真正的
销毁点只有 at-exit 钩子一处。

## 自证方式

- `[gpu] shared SDL_GPUDevice created: driver=metal handle=0x… (count=1)` 与
  `[gpu] shared SDL_GPUDevice destroyed (created=1)` 成对出现，且窗口日志
  `presenter=sdlgpu(metal), device=0x…`、合成日志
  `[gpu] compositor uses shared device handle=0x…` 与创建行句柄相同。
- `SharedDeviceCreateCount()` 反映已创建次数；三种配置的设备计数是
  `renderer=hardware` = 1、`renderer=software` = 0、
  `renderer=hardware` + `KRKR2_GPU_PRESENT=0` = 1（只有合成设备）。
- 实测覆盖：headless `--frames`（tslm 13 步两后端）、headless `--rpc=stdio`
  控制模式（step RPC 后 stdin EOF）、窗口 `win.close()`、窗口 `System.exit()`
  （后两者含 `KRKR2_GPU_COPY=1` 与 `MTL_DEBUG_LAYER=1`，均无 Metal 校验错误）。

## 未验证与风险

- `AcquireSharedDevice()` 里"成功创建→销毁→允许重建"的分支**未实测**：`main()`
  每个进程只选一个宿主，不触发重建；它是为了防止同一进程先后跑两个宿主时静默降级
  而写的防御代码（此前是 `std::call_once`，销毁后永远不再创建）。
- Android 生命周期（`SDL_EVENT_TERMINATING` → `session->ending` → 宿主尾部）只按
  代码推断会执行，没有真机运行；该平台 GPU 呈现仍是非默认的选开项。
- at-exit 时设备能安全销毁，前提是窗口 claim 已由 `TVPUninitScriptEngine` 释放。
  如果有人把窗口生命周期移出脚本引擎，或把该钩子的优先级调小到其它清理之前，
  就需要在销毁设备前显式遍历窗口解绑，否则会退化成"销毁仍被 claim 的设备"。
