# B2 窗口之后的输入、主循环与生命周期契约

Status: proposed（Cocos 时代子批次仅作历史；剩余契约按 2026-12-17 实施计划在 SDL3 宿主重做）

> **2026-12-17 说明**：Cocos 宿主已删除，本页前部的 Cocos 适配器、探针与验收均是历史证据，
> 不再作为当前实现或验收依据。当前宿主是 `cpp/core/host/sdl3/SdlHost.cpp`，共享输入在
> `cpp/core/input/`，帧入口在 `cpp/core/host/app/HostFrame.cpp`；实际待实施项以下文实施计划为准。

## 历史子批次摘要

早期 B2 在 Cocos 宿主上完成了输入状态/修饰键/取消/触摸按钮、post-update 存储、
HostLifecycle 通知、提交文本解码等提取与探针，过程、提交哈希与证据见
[Cocos 时代过程记录](2026-11-03-platform-contracts.log.md)。这些结果只保留为历史；
其中 SDL3 已验证的输入状态/坐标/IME 行为已汇入 `docs/subsystems/window-interface.md` 与
`docs/subsystems/input-state.md`，未完成项按下面的新计划重做。

## 实施计划（2026-12-17，SDL3 当前架构）

目标：把输入归属、帧推进、前后台与关闭/销毁从 SDL 宿主的分支实现提升为可单测的显式契约，
同时保留已通过的 SDL3 行为。不是恢复 Cocos 接口，也不重复已完成的输入状态/坐标/剪贴板工作。

### L0 固定行为矩阵与基线

- 以当前 `SdlHost.cpp` 的 `Window::Handle/SetFocused/UpdateTextInput/UpdateVisibility/RequestClose/OnCloseQueryCalled/InvalidateClose`
  和 `PumpFrame`、`Run`，以及 `Application.cpp` 的 `OnActivate/OnDeactivate/OnExit` 为唯一现状来源，
  列出事件 × 平台（桌面/Android）× 窗口角色的回调序：共享键释放、指针/触摸/手柄取消、文本输入停止、
  `HostLifecycle` 前后台通知、compact/System 激活事件、引擎帧推进/暂停、关闭询问与退出。
- 标出应当保持的差异：普通焦点切换取消输入但不自动发前后台；Android `WILL_ENTER_BACKGROUND`/
  `DID_ENTER_FOREGROUND`/`TERMINATING` 与桌面最小化不同；模态窗口限制其他游戏窗口输入；
  `--frames`/控制通道的虚拟时钟一命令一步。把现存测试与 Windows/Linux 探针列成回归基线，缺的关键序先加探针。

### L1 无后端的生命周期状态机

- 在 `cpp/core/host/` 增加不依赖 SDL/TJS/渲染类型的 `HostLifecycleState`（头 + `.cpp` + Catch2）：
  - 每个窗口保存 visible/focused/minimized/closePending/modal 与输入 generation；
    会话保存 foreground/background/suspended/ending、主窗口/焦点窗口身份。
  - 归一化输入事件：focusGained/Lost、shown/hidden、minimized/restored、suspend/resume/terminate、
    closeRequested/queryAnswered、windowInvalidated；输出幂等命令：取消某窗口输入、通知前后台、
    暂停/恢复帧、请求脚本关闭、隐藏/销毁窗口、结束会话。
  - SDL 事件到归一化输入、输出命令到实际 SDL/引擎调用都留在薄适配层；`HostLifecycle.h` 的两个通知函数
    保持现有外部语义，不把状态机类型泄进引擎模块。
- 验收纯状态测试：重复/乱序/快速 focus-minimize-restore、失焦期间迟到抬起与触摸取消、关闭否决后恢复焦点、
  模态下切窗、后台中收到退出、Android 未经过焦点直接进入后台、重复销毁；对照 L0 矩阵逐项断言输出序。

### L2 输入所有权与取消

- 明确每个窗口/会话唯一输入 owner（焦点 + visible + modal 约束 + generation），键盘、鼠标、触摸、手柄、
  文本输入提交与 IME 共用 owner 判定；替换散落的 `GetWindowActive()`/`focusedWindow` 即时判断。
- 统一取消入口：焦点丢失、最小化、隐藏、切后台、脚本切窗/模式切换、关闭时，按既定类别取消：
  物理/模拟指针与 capture、触摸、手柄虚拟鼠标/长按、共享 `KeyState::releaseAll()` 并投递一次对应抬起；
  失焦/后台期间不允许新按下，恢复后不自动重放旧键；队列中旧 generation 的迟到事件不得在恢复后生效。
- `input::TextComposition` 的清空/停止输入接入同一取消序（与文本编码边界计划的 T2 共用，不在两处各写一份）。
- 验收：在 `tests/unit/core/input` 已有状态测试之外加多窗口/模态/取消序契约；
  原生探针只用于真实 OS 焦点/设备层，不把注入事件叫物理设备验收。

### L3 主循环推进与暂停恢复

- 把 `HostFrame.h` 的三个入口与 `FrameStep`/`ModalFramePacer`、`MainThreadMessageQueue` 的关系写成显式契约：
  普通帧只经 `TVPUpdateEngineFrame → krkr::event::UpdateFrame`；消息/定时器统一走 `TVPProcessEngineMessages`；
  模态/控制通道复用同一推进函数，禁止嵌套重入造成同一帧双推进。
- 状态机决定 `PumpFrame` 是否允许调用引擎帧：桌面普通焦点丢失保持现有引擎推进口径（只取消输入）；
  硬挂起/Android background 不推进引擎帧、不消费游戏时间；恢复后从下一帧继续，不补发积压帧或重复定时器；
  控制通道/`--frames` 仍按命令/帧数各推进一格虚拟时间，不受真实墙钟影响。
- 检查恢复路径的 GPU/窗口资源：hidden/minimized/Android surface 恢复只重建宿主呈现资源，
  不重复初始化引擎/脚本；若设备丢失走现有 shared device/reset 契约。先写失败态测试再改实现。

### L4 关闭、退出与资源回收顺序

- 明确一条顺序并集中实现：关闭请求 → `onCloseQuery`（否决则仅清 closePending 并继续）；
  同意则按模态/主窗口规则隐藏或失效 owner；最后窗口关闭/`SDL_EVENT_QUIT`/Android `TERMINATING`
  进入 ending → 停止事件泵与后续脚本回调 → 取消输入/文本/模态 → 关闭原生对话框 →
  `TVPSystemUninit` → 销毁宿主窗口/呈现与 GPU 资源 → `ResetSharedDevice`。
- 保证关闭请求、系统退出、模态关闭重复到达只执行一次失效/退出；销毁期只丢弃状态不回调脚本；
  `MainThreadMessageQueue` 按 owner 取消待处理消息，音视频/定时器/设备清理各有明确归属，避免伪“正常退出”。
- 验收：脚本否决/接受关闭、模态中系统退出、关闭时仍按着键/有触摸/有组串、子窗口先于主窗口隐藏、
  ASAN/调试构建下重复进程退出无 UAF/泄漏；保留现有退出码语义与 `--frames` 正常收尾。

### L5 平台验收与文档收口

- 优先把 L1–L4 的纯契约用例和 SDL 事件序列单测跑在 full；再按平台补真实验收：
  Windows 原生切焦/最小化/模态与关闭否决；Linux X11 与嵌套 Wayland 的全屏/最小化/恢复/切焦/输入法取消；
  macOS 前后台/最小化/IME；Android 前台后台、surface 重建、触摸取消、TERMINATING 与正常退出。
- 已有注入/SDL 虚拟设备证据只声明其范围；物理设备、厂商 IME、多显示器高 DPI 和跨平台组合分别标注。
- 实现事实同步到 `docs/subsystems/window-interface.md`、`input-state.md`、`native-runtime.md`、
  `android-sdl3.md`，删除仍称 Cocos 为当前实现的旧句；本 note 的 Cocos 过程移到同名 `.log.md` 后只留决定与计划。

### 依赖、风险与完成条件

- 顺序：L0→L1；L1 输出驱动 L2/L3/L4，可并行补契约但不先改行为；L5 最后按平台验收。
  L2 的组串清空依赖文本编码计划的 `TextComposition`，若该模型未落地先用接口占位并在切换点保持现有行为。
- 最大风险是把“整理接口”做成行为重写导致游戏输入/存读档时序回归；每步先让 L0 探针转绿，再改宿主分支，
  保持脚本可观察顺序，不以删除检查或吞事件换全绿。Android/真实输入法缺设备时保持未验证。
- 完成条件：状态机与取消/关闭顺序有独立单测；现有 SDL3 回归不减少；各平台按 L5 提供可复跑证据；
  文档不再把 Cocos 历史当现状。未满足前本 note 保持 proposed。
