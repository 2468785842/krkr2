# 文本编码边界加固计划

Status: proposed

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

## 阶段 2（已实施并验证）

新增 `cpp/core/utils/Utf8File.h`：`TVPOpenUtf8File`、`TVPRemoveUtf8Path`，Windows 分支
走 `u8path` + `_wfopen`/`filesystem::remove`，其它平台直接交给 CRT。`TVPRemoveUtf8Path`
沿用 CRT 旧契约：路径不存在返回 false。注意 `filesystem::remove` 对不存在的路径返回 false
但不置错误码，因此不能用 `!ec` 判成功。

替换的站点：

- `TVPRemoveFile`/`TVPRemoveFolder`（`cpp/core/storage/impl/StorageImpl.cpp`）。原实现用
  `remove()`/`unlink()`；`unlink()` 对目录在任何平台都不成立，顺带修正。
- `_fileopen`（`StorageImpl.cpp`、`cpp/core/storage/UtilStreams.cpp`）——`TVPSaveStreamToFile`
  与解包落盘路径。
- 归档解包读入 `tTVPUnpackArchive::Prepare` 与 libarchive 分支（`UtilStreams.cpp`）。
- 7z 落盘（`cpp/core/archive/7z/7zArchive.cpp`）。
- 控制台日志文件（`cpp/core/utils/DebugIntf.cpp`）。
- 删除无调用者的 `dlopen`/`dlsym` 垫片（`cpp/core/host/platform/Platform_windows.cpp`）；
  确认过全仓无 `dlopen`/`dlsym` 引用，仓库也没有二进制插件加载路径。

新增 `tests/unit/core/utils/utf8_file_test.cpp`：在 `krkr2-测试-编码` 临时目录里往返
写读、删文件、删空目录、不存在路径不崩。

验证：`cmake --build --preset "Windows Debug Build"` 通过；
`ctest --test-dir out/windows/debug --no-tests=error` 220/220 通过（原 217 + 新增 3）。
端到端：`krkr2.exe --game out/cn-path/测试-ゲーム --headless --frames=30` 从含中日文的
目录加载 `startup.tjs`、按 UTF-8 解码、执行并退出 0。

## 阶段 4a（已实施并验证）

原实现是空壳：`TVPClipboardGetText` 恒 false、`SetText` 空。改成后端注入，与
`ITVDialogBackend`/`TVPSetDialogBackend` 同一套模式：

- `cpp/core/utils/ClipboardIntf.h` 新增 `ITVPClipboardBackend`（UTF-8 进出）与
  `TVPSetClipboardBackend`/`TVPGetClipboardBackend`。
- `cpp/core/utils/impl/ClipboardImpl.cpp` 做 UTF-8↔`ttstr` 转换后转调后端；无后端时
  保持"无剪贴板"的旧行为，无头宿主因此不受影响。
- `cpp/core/host/platform/ClipboardBackend.{h,cpp}` 用 SDL3 的
  `SDL_HasClipboardText`/`SDL_GetClipboardText`/`SDL_SetClipboardText` 实现，
  在 `SdlHost.cpp` 里紧跟 `TVPInitNativeDialogBackend()` 安装。

验证：窗口模式跑 `Clipboard.asText = "剪贴板-テスト-😀"`，TJS 读回一致，
外部 `Get-Clipboard` 拿到的 UTF-16 码元为 `55357,56832`，与源串逐码元相等。
`hasFormat(1)` 在剪贴板有文本时为真。

## 阶段 1（已实施并验证）

见下节"转换器统一"——实施过程中在剪贴板路径上暴露了代理对被编成 WTF-8 的真实缺陷，
因此把这一阶段提前做掉了。

## 转换器统一（阶段 1，已实施并验证）

原状：`cpp/core/tjs2/tjsConfig.cpp` 的 `TJS_wcstombs` 按 16 位码元逐个编码，代理对变成
两段 3 字节的 WTF-8；`TJS_mbstowcs` 拒收 4 字节 UTF-8。`cpp/core/storage/text/CharacterSet.cpp`
另有一套实现，同样截断补充平面字符。后果：交给 SDL/剪贴板/ffmpeg 的 UTF-8 不是严格编码，
对方按严格模式解码得到 U+FFFD。

决定：不新建模块，把 `CharacterSet.cpp` 改成委托 tjs2 的规范实现，避免两份实现给出不同
字节序列。

- `utf8_mbtowc`/`utf8_wctomb` 换成按标量工作的 `utf8_mbtowc_scalar`/`utf8_wctomb_scalar`：
  解码 1–4 字节并拒绝过长编码与 >U+10FFFF；编码 4 字节；代理值按 WTF-8 写 3 字节，
  保证 `charAt`/`substr` 产出的孤立代理可往返。
- `TJS_mbstowcs` 对 4 字节输入产出代理对，计数遍按 2 个码元计入（否则调用方少分配）。
- `TJS_wcstombs` 合并代理对后编码；孤立代理仍走 WTF-8。
- `TVPWideCharToUtf8String`/`TVPUtf8ToWideCharString` 保留原签名，转调上述函数。

验证：`tests/unit/core/tjs2/tjs_string_test.cpp` 新增 4 个用例（4 字节往返、
4 字节解码成代理对、孤立代理 WTF-8 往返、过长/越界 UTF-8 被拒绝）。
`ctest` 224/224 通过。端到端剪贴板与中文目录启动脚本均通过。

## 阶段 3（已实施并验证）

字形链路原来以 `tjs_char`（16 位）传字符码，补充平面字符被拆成两个代理码元：
`TextRender` 直接抛 `unexpected character: surrogate pair`，绘制与测量按两字计算。

- 新增 `cpp/core/visual/font/CharacterCode.h`：`tTVPCharCode`（32 位标量）与
  `TVPNextCodePoint`，代理对合并、孤立代理按原值返回。
- `tTVPFontAndCharacterData::Character` 加宽到 `tTVPCharCode`；FreeType 的
  `GetGlyph*FromCharcode`、`GetOulineData`、`LoadGlyphSlotFromCharcode`、
  `FontRasterizer::GetTextExtent`、`PrerenderedFont::Find` 一并加宽。SJIS 对应表
  只覆盖 BMP，`LoadGlyphSlotFromCharcode` 对补充平面跳过映射直接查 FreeType。
- `LayerBitmapImpl` 的 `DrawText` 与 `GetTextSize`、`FreeTypeFontRasterizer::
  GetGlyphDrawRect`、`LayerExDraw::getTextOutline` 改为按码点迭代。
- `TextRender` 不再抛异常：高位代理先缓存，低位到达时合成码点；孤立代理原样输出，
  字符名用 `charCodeToTtstr` 还原成代理对。
- 脚本可见语义不变：`String.length` 与 `onKeyPress` 仍按 16 位码元。

验证：`ctest` 228/228 通过，新增 `character_code_test` 覆盖 BMP、代理对合并、
孤立代理不越界、混合文本按码点与按码元计数不同。端到端在无头宿主里
`drawText("😀𠀋")` 不再报错，`font.getTextWidth` 给出 emoji=32、SIP=32、あ=32、
A=16、ああ=64，即补充平面字符按一个字计宽。

## 阶段 4b（部分实施）

已有：`tTVPImeMode` 管线（`WindowImpl.cpp` → `DrawDevice.cpp` → `SdlHost.cpp`）接到
`SDL_StartTextInput`/`StopTextInput`，输入区经 `SetAttentionPoint` 接
`SDL_SetTextInputArea`，脚本侧 `Window.imeMode`/`Layer.imeMode` 与 `im*` 常量都在。

本次做了两件不改变行为的事：

- `SdlHost` 处理 `SDL_EVENT_TEXT_EDITING`，把组串区间与文本记入 engine 日志；
  文本输入开关状态变化也记一条（含 `imeMode` 数值）。这两条只是可观测性，
  引擎仍然不渲染组串。
- 删除 `TVPShowIME`/`TVPHideIME`：只有声明与 Windows 空实现，全仓无调用者，
  与 `SetAttentionPoint` 的现行路径重复。

剩余缺口（需要产品决定，不是修 bug）：组串渲染。Windows 由 IME 自绘，Wayland 一类
平台要求宿主自绘，引擎没有对应 UI 通道；细粒度模式（`imHira` 等）在 SDL3 只能降级为开关。

## 端到端回归

`python tests/smoke/core/run_game.py sabbat --source games-local/sabbat --fresh
--output-dir out/smoke-utf8-sabbat`：22 步全部通过（`passed=True`，`failed=0`），
检查点 region 哈希 `f3324e5cc24295d96046ad44bc41abd3404e98b0101243e110f5bada345b10b1`
与 `steps.json` 期望一致，帧哈希 `2786980743623322070` 与 2026-12-06 记录相同。
说明转换器、路径、码点与剪贴板这一批改动没有改变该游戏的可观察行为。

## 未验证

- 阶段 2 的写盘路径（`_fileopen` 解包落盘、7z 落盘、控制台日志文件）只有编译与 helper
  单测覆盖，没有跑过真实的"解包到中文目录"流程；`TVPSaveStreamToFile` 目前无调用者，
  `TVPRemoveFile` 只被 `UtilStreams.cpp` 的解包流程调用。
- 阶段 4b 只加了日志与死代码清理，没有做组串渲染；IME 的运行时验收需要交互式桌面与
  真实输入法，本次未做。窗口模式自动化也受阻：脚本自建 `Window` 后 `System.exit()` 不会
  结束进程（去掉 IME 调用的对照脚本同样挂住），所以窗口路径只能手工验证。
- 阶段 3 的 `TextRender` 只做了代码级修改：该插件在本机构建里未注册
  （`new TextRenderBase()` 报 member not exist），端到端只覆盖 `drawText` 与字宽测量。
- 剪贴板只在 Windows 上验证；Linux/macOS 走 SDL3 同一实现但未实跑，Android 的 SDL 剪贴板
  依赖 Java 侧 `ClipboardManager`，未验证。
- 转换器改动影响全仓窄↔宽路径，目前只有单测与 Windows 构建覆盖；
  大端平台与 Linux/macOS 未编译验证。
- Linux/macOS/Android 只做代码阅读，未编译验证；`Utf8File.h` 的 POSIX 分支与改前等价。
