# 文本编码边界加固计划

Status: proposed（阶段 1/2/3/4a 已实施；IME 组串与跨平台真机验收待实施）

## 目标

在不动内部 UTF-16 表示、不改脚本可见语义的前提下，修掉编码边界上的实际缺陷：
路径的 Windows ANSI 泄漏、两套不一致的窄↔宽转换器、补充平面字符被拒绝/截断、剪贴板与
IME 缺失。内部全面 UTF-8 的取舍见[编码审计](2026-12-06-utf8-internal-encoding-audit.md)。

## 约束

- `String.length`/`charAt`/`substr` 仍按 UTF-16 码元；`onKeyPress` 仍逐码元派发（与原版
  Windows `WM_CHAR` 一致），只改消费侧不改生产侧。
- 每阶段独立可编译、可回滚，阶段间只通过一个共享 Unicode 模块耦合。
- 门禁：`cmake --build --preset "Windows Debug Build"` +
  `ctest --test-dir out/windows/debug --output-on-failure --no-tests=error`；新测试用
  `krkr2_add_catch2_tests` 登记；改过的文件跑 clang-format 20。

## 阶段

| 阶段 | 内容 | 依赖 | 规模 |
|---|---|---|---|
| 2 | Windows 边界：UTF-8 路径统一走宽字符 API | 无 | 小 |
| 4a | 剪贴板：SDL3 实现替换空壳 | 无 | 小 |
| 1 | 统一窄↔宽转换器，补 4 字节与孤立代理 | 无 | 小~中 |
| 3 | 码点正确性：排版/字形/测量按码点处理 | 1 | 中 |
| 4b | IME：组串通道，细粒度模式降级 | 需真机 | 中 |

阶段 2 与 4a 不依赖其它项，可以先做拿收益。
## 已定决策

- 转换失败：保持"返回失败、调用方抛错"，另加显式替换（U+FFFD）变体，不静默丢字节。
- 孤立代理：允许 WTF-8 往返。`charAt`/`substr` 天然能产出孤立代理，禁止会改变现有脚本行为；
  仓库内 Ciallang 已是此约定（`external/Ciallang/src/common/UTF16.hpp:7`）。
- IME 细粒度模式（`imHira`/`imKatakana` 等）在 SDL3 只有开关两态，接受降级并在文档记录。

## 已完成阶段摘要

| 阶段 | 结果 |
|---|---|
| 2 Windows 路径 | `Utf8File.h` 的 `TVPOpenUtf8File`/`TVPRemoveUtf8Path` 接管删除、打开、解包、7z 落盘与控制台日志；Windows 构建与 3 项文件单测通过 |
| 4a 剪贴板 | 后端注入 + SDL3 `ClipboardBackend`；Windows 实测 TJS 读写与 UTF-16 码元一致，单测未覆盖的平台见下 |
| 1 转换器 | `tjsConfig.cpp` 规范实现支持 4 字节 UTF-8 与孤立代理 WTF-8 往返，`CharacterSet.cpp` 委托它；4 项字符串单测通过 |
| 3 码点 | `CharacterCode.h` 合并代理对，字形/测量/`TextRender` 按标量处理；BMP/补充平面字宽与 6 项码点单测通过 |
| 4b IME | `imeMode`/锚点已接到 SDL3 文本输入与候选区，新增组串日志；**仍不渲染组串**，细粒度模式只能降级为开关 |

实现细节、逐条验证数字与历史命令见[过程记录](2026-12-06-text-boundary-hardening.log.md)。

## 已知边界（未验证）

- Windows 写盘路径只到编译/helper 单测，未真实执行“解包到中文目录”；`TVPSaveStreamToFile` 无调用者。
- 2027-01-02 在 Windows Debug（`a36e1216` + dirty working tree，full，TJS2）运行
  `ctest --test-dir out/windows/debug -R text-render-wrapping --no-tests=error`，1/1 通过。
  测试引擎 SHA-256 为 `35ad831e07d49e73889a040cfbec0092c47d656e58e08f0eebb9f97464232467`。
  [夹具](../../../../tests/unit/data/text_render/startup.tjs) 显式加载 `TextRender.dll`，使用默认 `user` 字体，
  验证 `a😀a` 返回三个字符，后一个字符的 x 等于 emoji 的 x 加字宽。未验收孤立代理和脚本绘制。
- 剪贴板只实测 Windows；Linux/macOS/Android 未编译实跑，大端平台未验证。
- 组串渲染缺失是产品口径问题，运行时 IME、候选窗与物理设备未验收；窗口自动化挂住问题未用于结论。
- 阶段 1/3 影响全仓宽窄转换，后续各平台回归时不得只跑新增单测。

## 实施计划（2026-12-17）

已落地的阶段 1/2/3/4a 不回滚；以下只安排剩余实现与验收，按依赖顺序推进。

### T1 收口现有边界的验证缺口

1. **Windows 写盘路径**：在含中文/日文的目标目录实际执行一次归档解包落盘、7z 落盘和控制台日志写入，
   核对文件内容、路径与错误码；`_fileopen`/`TVPSaveStreamToFile` 的无调用者或仅解包调用状态在完成后更新。
2. **TextRender 与剪贴板**：用注册了 `TextRenderBase` 的构建绘制并测量补充平面字符（含孤立代理边界），
   不能只以 `drawText` 替代；Linux/macOS 各做一次 SDL3 剪贴板读写，Android 记录 Java 剪贴板是否仍未接。
3. **平台编译矩阵**：Linux/macOS/Android 至少编译 `core_utils`、`tjs2`、`core_input`、`core_storage`
   及对应单测并跑转换器/UTF-8 文件/文本提交用例；大端平台当前无设备，保持未验证声明，不靠代码阅读关闭。
4. 每项把命令、平台、字体面与结果写回本 note 或对应子系统文档；失败先补最小单测再修。

### T2 组串（preedit）状态模型

1. 在 `cpp/core/input/` 增加无 SDL/TJS 依赖的 `TextComposition`（头文件 + 实现 + Catch2）：
   保存活跃窗口/图层锚点、UTF-8 组串原文、UTF-16 单元视图、选区/光标与 generation。
   SDL 的 `start`/`length` 以 UTF-8 字节计，转换时必须按完整标量钳制，非法/截断输入整段拒绝或显式替换，
   不能截出半个字符；补充平面字符的选区换算要有单测。
2. `SdlHost` 的 `SDL_EVENT_TEXT_EDITING` 不再只是写 debug 日志，而是更新模型；`SDL_EVENT_TEXT_INPUT`
   仍走现有 `input::decodeTextInput` → `onKeyPress` 提交路径。**preedit 不投递给脚本按键回调**，
   保持“组串由宿主显示、提交才产生字符事件”的原口径；提交先清组串再派发字符，取消/清空不产生提交。
3. 在焦点丢失、隐藏/最小化、IME 关闭或模式变化、切窗、后台/挂起、关闭与销毁时清空组串；
   锚点变化复用 `UpdateAttentionPoint()` 的坐标换算并更新模型。用 generation 丢弃迟到的旧组串事件。
4. 验收：合法/非法 UTF-8、BMP/代理对/组合字符、字节偏移落在多字节中间、重复编辑、提交/取消/失焦清理、
   旧窗口迟到事件全部有纯状态测试。

### T3 需要自绘组串的平台接入叠加显示

1. **先定产品口径**：Windows/macOS/X11 通常由系统 IME 自绘，重复绘制会更糟；Wayland 一类客户端自绘平台
   才需要引擎补位。建议默认 `auto`，仅对需要宿主自绘的平台开启，并提供显式覆盖开关供真机排查。
2. 在 SDL 宿主呈现侧实现只读组串叠加层：在锚点矩形附近绘制组串文本、光标/选区，按窗口坐标裁剪，
   多窗口时只画当前拥有焦点的窗口；复用现有字体/字形图集与 GPU 呈现，不进入脚本 Layer 树，
   不改图层状态、存档或帧哈希的脚本可见语义。无法创建叠加资源时退回仅日志，不阻断提交。
3. 不接管按键路由、候选窗或语言转换模式；`imHira`/`imKatakana` 等仍按既有开关降级，
   preedit 的生命周期与输入开关/焦点由 T2 模型统一决定。
4. 验收：Wayland 嵌套环境 + Fcitx5 实际输入中日文与 emoji，截取候选移动、组串显示、提交、取消、
   失焦清空、恢复后新输入；Windows/macOS/X11 做“无重复组串”回归并记录人工验收边界。

### 交付与完成条件

- 增补 `tests/unit/core/input/` 的组串模型用例并在 full/platform 范围登记；现有 8 项提交编解码与 UTF-8 文件测试不减少。
- 更新 `docs/subsystems/input-state.md` 的“当前仍缺”表述；Android 厂商 IME/候选窗证据独立记录，不用桌面结果替代。
- 完成标准：T1 各平台证据可复跑；T2 单测覆盖提交/取消/清理；T3 至少在需要自绘的真实 Wayland + 输入法上可见、
  可提交、可取消且无重复字符。未具备真机/输入法的平台明确保留未验证，不把日志当通过。
