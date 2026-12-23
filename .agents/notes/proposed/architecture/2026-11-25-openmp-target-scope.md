# OpenMP 选项没有传到实际任务执行目标

Status: proposed（O1 契约测试、O2 归属修复、O3 异常安全已落地；Linux 编译闭包与同机性能基线待补）

## 现象与证据

依赖审计基线 dev `b6cb999`，Linux/GCC 14.2/Release/SDL3-only，PSD ON、UI test driver OFF。
`cpp/core/CMakeLists.txt` 在 krkr2core INTERFACE 上查找/传播 OpenMP，
但含 `#pragma omp parallel for` 的 `utils/impl/ThreadImpl.cpp` 由 core_utils_module 编译，
没有反向依赖该聚合接口。实际 compile_commands 中 87 个消费者含 -fopenmp，ThreadImpl.cpp 不含。
全仓直接 pragma 仅发现此处；RenderManager.cpp 多处调用 TVPExecThreadTask。

这能证明本次 Linux 构建的选项归属错误，不能凭目录结构推断每个平台/外部工具链都相同。
SDK/源码审计证据由 `scripts/audit_dependencies.py` 保存于 `out/dependency-audit/*.json`。
本轮依赖精简没有修改任务调度或假称 OpenMP 已被替换。

## 建议下一步

先验证 TVPExecThreadTask 的任务次数/索引、零或单线程、异常、嵌套调用、并行度和资源失败契约，
记录同机像素基线与 CPU 场景耗时。然后选择：

- 将 OpenMP 的查找、选项与链接移到真正编译循环的 core_utils_module，保留其他平台行为；或
- 抽出与 TJS/宿主无关的标准线程调度，供 ImageOps 与共享渲染任务使用，避免新建反向依赖环。

不能仅删除 find_package 让 pragma 静默变串行，也不能仅开启并行后把线程内异常/数据竞争留给游戏。
完成条件为对应契约测试、实际编译/链接闭包、软件图像像素、异常路径及同机性能证据。

## 实施计划（2026-12-17）

目标：先修正“启用选项落在聚合 INTERFACE、唯一含 pragma 的 TU 没吃到”的归属错误，再用契约测试决定保留
OpenMP 还是替换为可控的标准线程实现。两步分开提交，避免把构建修复和调度重写绑在一起。

### O1 固化任务契约与基线

- 在 `tests/unit/core/utils/` 新增任务执行测试，并登记进 full/platform 范围；当前没有
  `TVPExecThreadTask` 的直接单测。至少断言：
  - `numThreads=0/1/2/多线程` 的调用次数与索引集合分别明确（0 不调用、1 只在索引 0 调用一次；
    多线程每个索引恰好一次、无越界）；请求数大于硬件线程数和 `TVPGetThreadNum()` 上限时行为确定。
  - 任务函数抛异常时：不终止进程、已启动索引都收敛后再向调用线程重新抛出首个异常（可观察原异常类型/消息），
    不允许异常穿过 OpenMP 并行区；若决定不支持异常，必须先改接口契约为不抛出并更新调用方，不能留 `std::terminate`。
  - 任务内再次调用 `TVPExecThreadTask` 不饿死/不死锁；并行度与 `TVPGetThreadNum()` 的运行时覆盖一致。
- 在 Linux/GCC 上记录 `compile_commands.json` 归属基线、PSD ON 的软件图像/渲染像素与 CPU 场景耗时；
  性能数据标明 Release/Debug、CPU、线程数与固定 seed，存 `out/` 并在本 note 记摘要。

### O2 修正编译/链接归属（推荐先落地）

- 从 `cpp/core/CMakeLists.txt` 的 `krkr2core INTERFACE` 移除 OpenMP 的查找、编译选项与链接传播；
  其他确实需要并行支持的 target 若存在，各自声明私有依赖，不用全局污染代替。
- 在 `cpp/core/utils/CMakeLists.txt` 为真正编译 `utils/impl/ThreadImpl.cpp` 的 `core_utils_module`
  查找并 **PRIVATE** 链接 `OpenMP::OpenMP_CXX`/编译选项；保持非 OpenMP 平台与 Apple 现状，显式选择实现，
  不让 pragma 在未启用时静默退化为串行。
- 核对 Linux/GCC 的 `compile_commands.json`：`ThreadImpl.cpp` 含启用参数，其他无关 TU 不再被迫带
  `-fopenmp`；检查最终可执行文件的链接闭包含对应运行库，Android/Windows 至少完成配置/编译，缺环境处标明。

### O3 异常安全与实现取舍

- 若保留 OpenMP：在 `TVPExecThreadTask` 内按索引捕获 `std::exception_ptr`，并行区只写独立槽位，
  结束后在调用线程重抛；索引 0 单线程路径保持同样异常语义。
- 若目标平台要求去 OpenMP：抽出无 TJS/渲染依赖的标准线程任务层（固定工作线程或按请求唤醒，不依赖渲染管理器），
  核对嵌套调用与线程上限，直接替换 `ThreadImpl.cpp` 的 OpenMP 分支。此项依赖 O1 基线，作为独立后续提交；
  在决定前不删除 `find_package` 让现有并行静默消失。

### 验证与完成条件

- 跑新增任务契约测试、core/utils 相关单测、同机像素与 CPU 场景对比；结果不劣于基线，差异需有解释。
- 记录 Linux/GCC 实际编译与链接闭包；Windows/MSVC、Android 未实际验证的范围保持写明。
- 满足原完成条件（契约、真实目标归属、像素、异常、性能）后，把决定与实际命令写入本 note 及构建文档。

## 2026-12-23 实施记录

- O2：`find_package(OpenMP REQUIRED)` 与 `OpenMP::OpenMP_CXX` 从 `cpp/core/CMakeLists.txt`
  的 `krkr2core INTERFACE` 移到 `cpp/core/utils/CMakeLists.txt` 的 `core_utils_module`
  **PRIVATE** 依赖，保留 `if(NOT APPLE)` 条件。Windows Debug 的
  `out/windows/debug/compile_commands.json` 中 `utils/impl/ThreadImpl.cpp` 已带 `-openmp`，
  其他域的 TU 不再继承 OpenMP 选项（仅 core_utils_module 的 17 个 TU 带该选项）。
- O3：`TVPExecThreadTask` 对 `numThreads <= 0` 直接返回、`== 1` 在调用线程执行；OpenMP 并行区
  按索引捕获 `std::exception_ptr`，收敛后在调用线程按索引顺序重抛，避免异常穿过并行区触发
  `std::terminate`。`USING_THREADPOOL11` 分支保持原 `future.get()` 语义。
- O1：新增 `tests/unit/core/utils/thread_task_test.cpp`（登记 `thread_task_tests`），覆盖
  0/1/2/多索引恰好一次、异常重抛与已启动任务收敛、嵌套调用、`TVPGetThreadNum` 覆盖与上限。
  Windows x64 Debug：`thread_task_tests.exe` 6 用例 76 断言通过。
- 未完成：Linux/GCC 的 compile_commands/链接闭包与 PSD ON 像素/耗时基线（本机只有 Windows
  MSVC），Windows Release 与 Android 未实际验证；原 note 的 O1 性能基线仍未记录。
