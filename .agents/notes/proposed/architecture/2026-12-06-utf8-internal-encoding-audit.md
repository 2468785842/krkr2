# 引擎内部统一 UTF-8 的可行性审计

Status: proposed

## 问题

评估"引擎内部（含插件接口）一律 UTF-8，外部输入与系统输入在边界转成 UTF-8"这一方向：
优缺点、难点、以及是否值得在这套代码库上实施。审计基于工作树 `d938045` + 未提交的
motionplayer 改动，只读代码，未做编译或游戏验证。

## 当前事实

- 内部是 UTF-16：`typedef char16_t tjs_char`（`cpp/core/tjs2/tjsTypes.h:44`），字符串对象
  `tTJSVariantString` 按码元存储，`GetLength()` 返回 UTF-16 码元数（`tjsVariantString.h:61`、
  `tjsVariantString.cpp:500-504`）。
- 窄侧已经是 UTF-8，不是 ANSI：`TJS_wcstombs`→`utf8_wctomb`（`tjsConfig.cpp:332-380`），
  `AsStdString()` 走 `tTJSNarrowStringHolder`（`tjsString.h:110-126`）。全仓 150 处
  `AsStdString()` 把它当 UTF-8 用（路径、日志、SDL、fopen、GTK）。
- 也就是说提案的后半句"外部转 UTF-8"**已经实现**，现存的编码二元结构是
  「外部/窄 = UTF-8，内部/宽 = UTF-16」。
- 体量：`tjs_char` 1659 处 / 196 文件，`TJS_W(...)` 3061 处 / 202 文件，`ttstr` 2760 处 /
  285 文件（`cpp` + `platforms`，共 733 个 C++ 源文件）。
- 仓库**没有二进制插件加载路径**：`iTVPFunctionExporter`、`TVPGetFunctionExporter`、
  `tTVPV2LinkProc` 整段在 `#if 0` 内（`cpp/core/plugin/PluginImpl.h:21-85`），
  `PluginImpl.cpp` 无 `dlopen`/`LoadLibrary`，`.tpm` 只把后缀换成 `.dll` 查内建静态注册表
  （`PluginImpl.cpp:117-146`）；`Platform_windows.cpp:64-65` 的 `dlopen`→`LoadLibraryA` 垫片
  全仓无调用者。所有插件是静态库 + WHOLE_ARCHIVE（`cpp/plugins/CMakeLists.txt:4,58-79`）。

## 逐层证据

### TJS2 核心（最难）

- 脚本可见语义就是 UTF-16 码元：`String.length`（`tjsInterCodeExec.cpp:158-162`）、
  `s[n]`、`charAt`、`indexOf`（`TJS_strstr`）、`substring/substr`（`ttstr(s+start,count)`）
  全按码元下标或指针算术。改编码后 `"😀".length` 从 2 变 4（字节）或 1（码点），二者都与
  原版不一致；要保住 2 就得在 UTF-8 上维护码元→字节映射，下标 O(1) 退化为 O(n) 或加索引缓存。
- 先例在仓库内部已有：Ciallang 就是 UTF-8 内部，但它用 **WTF-8** 而非严格 UTF-8，并额外提供
  `utf16Length`/`utf16Slice` 维持码元语义（`external/Ciallang/src/common/UTF16.hpp:7`、
  `UTF16.cpp:92-107`）。即"内部 UTF-8"并不能消除 UTF-16 语义，只是把定长换成映射。
- 词法假设定长码元：标识符续字符 `*ptr > 0x0100`、`TJS_iswalpha` 用 `ch & 0xff00`
  （`tjsLex.cpp:36-57,1505-1506`）、`0xFFFF` 跳字符哨兵（`tjsLex.cpp:30,66-73`）。
  UTF-8 前导/续字节不满足这些判据，CJK 标识符会变成语法错，且失败形态是"报错"不是降级。
- 字节码与存档绑定 2 字节宽度：序列化 8 处 `sizeof(tjs_char)`（`tjsBinarySerializer.cpp:168`
  等）+ 头文件读写（`tjsBinarySerializer.h:232-246`）、loader 固定 2 字节读并对齐
  （`tjsByteCodeLoader.cpp:133-141`）。旧 .tjs 预编译字节码与存档全部失效，必须升 VER_TAG。
- 正则硬编码 `ONIG_ENCODING_UTF16_LE`（`tjsRegExp.cpp:307`），区域偏移靠 `/sizeof(tjs_char)`
  换算（`:100-101,153,159,705-714`）；改 UTF-8 后除法变成字节下标，`lastIndex` 语义改变。
  顺带：`ONIG_ENCODING_UTF16_LE` 硬编码本来就使大端平台错误，改 UTF-8 反而修掉。
- 编译期宽度断言会直接拦住：`static_assert(sizeof(tjs_char)==sizeof(char16_t))`
  （`TextStream.cpp:174`）、`sizeof(tjs_char)` 必须是 2 或 4 否则抛
  `TVPTjsCharMustBeTwoOrFour`（`StorageGlobals.cpp:13-38`）。
- 源码加载链是"探测 → 转 char16_t → 编译"（`TextEncoding.cpp` →`TextStream.cpp:140-168`）；
  改编译期持 UTF-8 能省掉全量转码，但 cp932/gb18030 源仍必须真转码，且行/列偏移从码元变字节，
  `SrcPosToLine` 二分（`tjsScriptBlock.cpp:154-166`）与报错片段要高亮同步改。

### 插件（比预期轻，但文件格式重）

- ABI 边界只有三种字符串形态：`const tjs_char*`、`const char*/unsigned char*`（已是 UTF-8）、
  `ttstr`（`ncbind.hpp:446-498`）；回调签名本身编码中性。宽窄分派集中在
  `ncbind.hpp:486,493` 两处 `NumTag`，改宽后二者签名重复，需删一个。
- 因为无二进制装载，**不存在"外部插件需重编"问题**——这一点与常见直觉相反。
- 真正的硬点是把 UTF-16LE 字节写进文件/哈希的地方：`saveStruct` 固定写
  `sizeof(tjs_char)`（`saveStruct.cpp:32-45`，见 `docs/reference/plugin-parity.md:278`）、
  `util_generic` 的 SHA-256 按 UTF-16LE 字节计算以对齐旧 DLL（`plugin-parity.md:31`）、
  `scriptsEx` 用 `sizeof(tjs_char)` 做 memmove 拼 `(const)[…]`（`scriptsEx.cpp:943-951`）。
  改编码会**静默改变**这些输出，不报错。
- 逐码元处理文本：`layerExDraw` 逐码元取字形与数行
  （`LayerExDraw.cpp:3307-3338`）、`TextRender` 显式拒绝代理对（`TextRender.cpp:868-870`）、
  `csvParser` 按 index 切片（`:144-191`）。UTF-8 下按字节走会切碎 CJK。
- 已有一半插件内部是 UTF-8：motionplayer、psbfile 的键是 `std::string`，只在 ABI 处
  `AsStdString()` 往返（`Player.h:46,667-716`、`PSBMedia.cpp:26-56`）。

### 平台边界（改造面最大，但多为机械修）

- Windows 路径走宽字符（`_wopen` `StorageImpl.cpp:375`、`_wstat64`、`_wfopen`、`MoveFileExW`），
  POSIX 转 UTF-8 后 `open()`——这套已经正确。
- 遗留的"UTF-8 当 ANSI"点仍在：`remove()/unlink()`（`StorageImpl.cpp:194-206`）、
  `fopen(AsStdString())`（`StorageImpl.cpp:1037-1045`、`UtilStreams.cpp:270-279`、
  `7zArchive.cpp:217`、`DebugIntf.cpp:256`）。中文安装路径在这些分支上会失败，
  与已正确的 `Platform_windows.cpp:288-331` 并存。
- 两套窄↔宽转换器语义不一致：`TJS_mbstowcs` 只认 ≤3 字节且可抛错（`tjsConfig.cpp:279-329`），
  `TVPUtf8ToWideCharString` 认 4-6 字节但只输出单 code unit（`CharacterSet.cpp:103-179`）；
  UTF-16→UTF-8 方向永远不产生 4 字节（代理对编成两段 3 字节）。
- 输入已经按 UTF-16 单元走：SDL 的 UTF-8 提交经 `encodeTextInput` 转 UTF-16
  （`input/TextInput.cpp:6-41`），代理对被拆成两次 `onKeyPress`。
- 缺的是宿主能力而非编码：`TVPShowIME/TVPHideIME` 空实现（`Platform_windows.cpp:336`）、
  剪贴板恒 false（`utils/impl/ClipboardImpl.cpp:17-19`）。
- 日志双编码：spdlog 走 UTF-8，dump 文件写 UTF-16LE + BOM（`DebugIntf.cpp:262-322`）。
- 文本渲染按 code unit 累加宽度（`LayerBitmapImpl.cpp:1436-1466`），UTF-8 内部要全改。

## 优点

1. 与所有外部库天然一致：SDL3、ffmpeg、spdlog、GTK、Oniguruma 的 UTF-8 模式都是字节串，
   边界转换次数从"每次进出"降到"只在非 UTF-8 源与 Windows 宽字符 API 处"。
2. 消除代理对带来的全部坑：现在 `TextRender.cpp:868` 直接抛异常、字符回调被拆成两次、
   `TVPWideCharToUtf8` 在 UTF-16 码元层面转换（`CharacterSet.cpp:17-100`），UTF-8 + 码点处理能
   一次性解决补充平面字符。
3. 消除字节序敏感：`ONIG_ENCODING_UTF16_LE` 这类硬编码即可去掉，大端平台不再需要专门分支。
4. 与仓库里已经存在的 Ciallang（UTF-8 内部，`external/Ciallang`）同构，若将来以它替换 tjs2，
   桥接层可整体删除；ASCII 为主的日志/路径/脚本片段内存占用减半。
5. 工具链友好：脚本、日志、dump、调试器、外部编辑器都能直接读，不必再处理 BOM 与 UTF-16。

## 缺点

1. **脚本可见语义改变**，这对兼容引擎是最高代价：`length/charAt/substr/indexOf/lastIndex`
   的单位是 16 位码元。保语义要付映射成本，改语义就与吉里吉里不一致。没有两全方案。
2. 旧字节码、旧存档、旧 struct 文件（`saveStruct`）与 `util_generic` 哈希输出全部失效，
   且部分失效是静默的。
3. CJK 文本内存 +50%（UTF-8 三字节 vs UTF-16 两字节），游戏文本/键值表是热数据；
   短字符串内联容量 `TJS_VS_SHORT_LEN 21` 按码元算，也要重定。
4. O(1) 下标与切片消失，热路径（KAG 标签解析、逐字符排版、正则替换）要改为游标或索引缓存。
5. 全仓 1659 处 `tjs_char`、3061 处 `TJS_W`、2760 处 `ttstr` 一次性改动，无法分批编译通过；
   期间所有平台/插件测试基线同时失效。

## 难点排序

1. 语义级：`String.length` 与字符下标的单位（否决级，必须先定契约）。
2. 语义级：词法启发式与哨兵（一处漏改 = 全部 CJK 源码语法错）。
3. 工程量级：字节码 + 存档 + `saveStruct`/`util_generic` 的 UTF-16LE 格式，需版本化与旧档只读。
4. 工程量级：约千处机械替换 + 两套转换器统一（含 4 字节与孤立代理往返）。
5. 语义级：正则区域偏移与 `lastIndex`（现有代码已有一处漏除法的单位混用）。
6. 平台级：Windows 遗留 ANSI 调用点（与编码方向无关，本来就该修）。

## 建议路径

具体阶段、依赖与已定决策见[文本编码边界加固计划](2026-12-06-text-boundary-hardening.md)。
不建议在现有 tjs2 上做全面内部 UTF-8 替换，收益主要是"少几处转换"，代价是脚本语义、
存档格式与全部测试基线。建议按下面顺序做，先拿走低风险的收益：

1. **统一转换器**：合并 `TJS_mbstowcs`/`CharacterSet.cpp` 两套为一份 UTF-8↔UTF-16 实现，
   支持 4 字节与孤立代理往返；顺带修掉 `TVPWideCharToUtf8` 的码元级转换。
2. **补完 Windows 边界**：把 `StorageImpl.cpp:194-206,1037-1045`、`UtilStreams.cpp:270`、
   `7zArchive.cpp:217`、`DebugIntf.cpp:256` 改成 `u8path` + 宽字符 API，与
   `Platform_windows.cpp:288-331` 一致；删掉无调用者的 `dlopen`/`LoadLibraryA` 垫片。
3. ** Unicode 正确性留在 UTF-16 内部**：文本渲染、字符回调、`pushCharacter` 改为按码点处理
   （代理对合并），而不是靠换编码解决。
4. **宿主能力补齐**：剪贴板（`CF_UNICODETEXT`）、IME 组串通道——这两项与编码统一无关，
   但更影响中文/日文游戏可用性。
5. 若目标是最终换成 Ciallang（UTF-8 内部），则把"内部编码"当作替换的一部分推进，
   在 `tjs2` 上做的第 1、2 步仍可复用，且不必先改 tjs2 内部。

## 备选（若坚持全面内部 UTF-8）

需要同时满足：`tjs_char` 一次性改成 `char`（含 `TJS_W` 宏与全部字面量）、字符串类内置
码元↔字节映射以保证 `length/charAt` 语义、字节码与存档升版本并保留旧档只读路径、
`saveStruct`/`util_generic` 在边界转回 UTF-16LE、正则换 `ONIG_ENCODING_UTF8` 并重定
`lastIndex`。这是一次跨 196 个文件的破坏性改造，应先做契约决策（语义保/不保）再动代码。

## 未验证

- 未编译、未跑测试、未上真机；所有结论来自源码阅读。
- 原版吉里吉里的 `String.length` 单位是同构推断（upstream 用 16 位 `wchar_t`，
  见 `docs/reference/plugin-parity.md:212`），未运行参考 exe 对拍。
- 未量化 UTF-8 内部对具体游戏的内存与帧时间影响；CJK 内存 +50% 是按字节数推算，非实测。
- Android/macOS 分支只读代码，未在设备上验证路径与 IME 行为。
