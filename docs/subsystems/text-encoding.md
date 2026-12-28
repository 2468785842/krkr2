# 文本编码识别

文本流读入后由 `cpp/core/storage/text/TextEncoding.cpp` 决定编码，`TextStream.cpp` 只负责按结果
解码。引擎只认实际会用到的几种：UTF-8、UTF-16、UTF-32、cp932、gb18030、big5、euc-kr、
windows-1252；不再依赖统计式检测库（`uchardet` 已从清单移除）。
旧 `cpp/core/utils/encoding/` 下的 GBK/JIS 到 Unicode 查表没有调用者，已删除；外部编码转换统一由
Boost.Locale 完成。

## 判定顺序

1. **BOM**：UTF-32LE/BE（4 字节，最长优先，`FF FE 00 00` 不会被当成 UTF-16LE）、
   UTF-8（3 字节）、UTF-16LE/BE（2 字节）。
2. **`-readencoding=`**（`TVPForceReadEncoding`）：非 BOM 文件强制使用该编码；BOM 仍然优先。
3. **无 BOM 的 UTF-16**：奇/偶字节的 NUL 分布明显偏向一侧时判 UTF-16LE/BE。
4. **纯 ASCII**：按 UTF-8 处理（两者字节一致）。
5. **严格 UTF-8**：整段校验通过才判 UTF-8，拒绝过长编码、代理区与超出 U+10FFFF。
6. **候选打分**：cp932、gb18030、big5、euc-kr、windows-1252。

候选先按 `boost::locale::conv::stop` 严格解码，任何非法序列直接淘汰；再对解出的文字打分：

| 特征 | 分值 |
|---|---:|
| 假名（U+3040–U+30FF） | +10/字 |
| 谚文（U+AC00–U+D7A3） | 常用音节 +9，其余 +1 |
| 汉字（U+4E00–U+9FFF） | 常用字 +6，其余 +2 |
| 西欧重音字母（U+00C0–U+024F） | +3/字 |
| 控制字符、DEL、私用区 | −40/字 |

简体/繁体各有一张常用字差集表（如 这/這、个/個、说/說），命中时给对应候选再加分。
最高分领先次高分至少 8 分才算"可信"，并把该编码记为进程默认；后续文件打分时默认编码 +4，
避免"大段 ASCII + 少量日文"的小文件在 cp932 与 gb18030 之间摇摆。

二进制内容、全部候选失败或分差不足时退回默认编码（初始 UTF-8），`TextStream.cpp` 用
warn 记录；正常判定只在 debug 级别记录文件名与编码。

## 内部表示与转换

内部字符串是 UTF-16：`tjs_char` 为 `char16_t`，TJS 字符串按码元存储、按码元索引。窄字符串
（`AsU8String()`、`std::string` 路径、日志、SDL 调用）一律是 UTF-8，不是系统 ANSI 代码页。

转换只有一份实现：`cpp/core/tjs2/tjsConfig.cpp` 的 `TJS_wcstombs`/`TJS_mbstowcs`。
代理对编成 4 字节 UTF-8，孤立代理按 WTF-8 三字节往返（`charAt`/`substr` 能产出孤立代理），
过长编码与超过 U+10FFFF 的序列直接拒绝而不是截断。
`cpp/core/storage/text/CharacterSet.cpp` 的 `TVPWideCharToUtf8String`/`TVPUtf8ToWideCharString`
保留原签名，内部委托给这两个函数，因此交给 SDL3、剪贴板、ffmpeg 的字节可以直接按严格
UTF-8 解码。

字形链路另有一套按码点的表示：`cpp/core/visual/font/CharacterCode.h` 的 `tTVPCharCode` 是 32 位
标量，`TVPNextCodePoint` 负责合并代理对。绘制、字宽测量与字符缓存都用它，所以补充平面
字符按一个字处理；脚本可见的 `String.length` 与 `onKeyPress` 仍按 16 位码元。

## 与脚本、命令行

- `Scripts.textEncoding` 的 getter/setter 读写这个默认值；`sjis` / `shift_jis` 归一成
  `cp932`。
- `-readencoding=Shift_JIS` 仍是强制手段：整局按该编码解非 BOM 文本，用于个别素材仍判错
  的场合。用了它之后粘性默认不再学习。
- 验证：`tests/unit/core/storage/text/text_encoding_test.cpp` 覆盖 BOM 优先级、ASCII/UTF-8、
  无 BOM UTF-16、cp932（含"大段 ASCII + 少量日文"）、GBK/Big5 简体繁体区分、EUC-KR、
  强制编码与粘性默认、二进制回退。

## 保存与异常边界

- `Dictionary.saveStruct`、`Array.save` / `saveStruct` 的文本、加密及压缩写入在显式结束时完成压缩收尾和文件提交；二进制保存也显式调用 `Finalize()`。失败作为 TJS 异常返回，脚本的 `try/catch` 可以得到包含文件名的错误消息。
- 本地缓冲文件流在 `Finalize()` 中提交并检查写入/关闭结果；错误或异常退出时 `Discard()` 清除未提交缓冲。析构函数不再抛出写入异常，旧的直接删除流的调用者仍保留尽力提交行为，失败写日志。已经直接写入本地文件的数据不保证可回滚；这不是原子替换或断电保护方案。
- `tests/smoke/repros/textstream_repro.py` 使用目录作为不可写目标，覆盖普通、压缩和二进制字典保存、数组保存的可捕获错误以及后续成功往返读写。旧式消息模板 `%1`–`%9` 的格式化回归由 `tests/unit/core/message/msg_i18n_test.cpp` 覆盖。

## 已知边界

- 无 BOM 且几乎不含 NUL 的 UTF-16（例如纯 CJK 的 UTF-16）识别不出来：没有 BOM 时没有可靠
  判据，通常落到 cp932 或 gb18030。需要时用 `-readencoding=UTF-16LE`。
- 同一局混用多种非 UTF 编码时，粘性默认只影响打分先验，不会覆盖 BOM、UTF-8、UTF-16 这类
  硬判据。
- 打分表用码点写死常用字，新增语种（例如泰文、俄文）需要补表，而不是改权重。
- Android 不依赖 Bionic 自带 iconv：它只支持少数 Unicode 编码（cp932/gb18030/big5/euc-kr/
  windows-1252 的 `iconv_open` 都失败），且 `iconv(cd, NULL, NULL, ...)` 刷写会崩溃。
  `vcpkg/ports/libiconv` 覆写让 Android 构建 GNU libiconv，`vcpkg-cmake-wrapper.cmake` 在
  Android 强制 `Iconv::Iconv` 指向它；Boost.Locale 因此使用 GNU libiconv 完成非 Unicode
  编码检测与转换。`ProbeTitle.cpp` 的 UTF-8 分支另走 `utf_to_utf`，不经过 iconv。
