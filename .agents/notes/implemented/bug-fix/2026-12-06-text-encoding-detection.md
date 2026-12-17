用确定性编码检测取代 uchardet

Status: implemented

## 问题

`storage/text/TextStream.cpp` 用 uchardet 对无 BOM 文本做统计检测。它判错时不抛错：
`boost::locale::conv::to_utf` 默认 `skip`，非法字节被丢掉，于是脚本读进来的字符串
已经是坏的，表现成"图层建出来但没有像素"这类比特位级别的症状。

sabbat 解包树在不传 `-readencoding=Shift_JIS` 时立绘不显示（业绩记录见
[角色帧差 note](../../implemented/game-compat/2026-12-05-sabbat-character-frame-diff.md)），
就是这个检测判错。

## 证据

- uchardet 只被 `TextStream.cpp` 用一次，且没有"限定候选集"的 API。
- 用新检测器扫 `games-local/sabbat` 的 576 个文本素材：460 个 cp932、88 个
  UTF-8/ASCII、28 个无 BOM UTF-16LE（`k2compat/*.tjs`），39 个低置信项全部是
  `FE FE` 开头的加密/压缩素材，引擎在检测前就走密文分支，不受影响。
- 之前最容易判错的形状是"大段 ASCII + 少量日文"的映射表：`main/imagenamemap.csv`
  （46 KB，16 假名/34 汉字）、`main/imagedressmap.txt`、`fgimage/*/*_info.txt`
  （cp932 与 gb18030 都能严格解码）。新检测器对它们全部给出 cp932 且置信。
- 规格判据来自原版行为：上游 TVP 的 `TextStream_mbstowcs` 按 sjis→utf8→gbk 顺序试解
  并进程级缓存（`git show 4b0aa475^:cpp/core/storage/text/TextStream.cpp`），本来就是确定性
  选择，不用统计模型。

## 决定

- 新增 `cpp/core/storage/text/TextEncoding.{h,cpp}`：BOM（UTF-32 先于 UTF-16）→ 强制编码 →
  无 BOM UTF-16 的 NUL 分布 → 纯 ASCII → 严格 UTF-8 → 候选表严格解码 + 打分。
  候选为 cp932 / gb18030 / big5 / euc-kr / windows-1252，用 `conv::stop` 解码，
  非法序列直接淘汰。
- 打分只看"解出来是不是常用文字"：假名 +10、常用谚文 +9、常用汉字 +6、其余文字
  +1~+2、控制字符与私用区 −40；简繁差集表给对应中文候选加分。领先次高分 ≥8 才算
  可信，并记为进程默认（后续文件 +4 先验）。
- `TextStream.cpp` 用检测结果替代原 BOM/uchardet 分支，按结果打 debug（正常）或
  warn（低置信、退回默认编码）；`TVPSetDefaultReadEncoding` / `TVPForceReadEncoding`
  改为委托新模块，`TVPGetDefaultReadEncoding` 不再返回临时对象的指针。
- 删除 `vcpkg.json` 的 `uchardet`、`core_base_module` 的 `find_package(uchardet)`，
  `docs/subsystems/dependency-audit.md` 记录移除。

## 验证

- `cmake --build --preset "Windows Debug Build"`：通过（应用、工具、测试）。
- `ctest --test-dir out/windows/debug --output-on-failure --no-tests=error`：
  217 项通过。新增 `tests/unit/core/storage/text/text_encoding_test.cpp` 10 个用例，
  覆盖 BOM 优先级（含 UTF-32LE 的 `FF FE 00 00`）、ASCII/UTF-8、无 BOM UTF-16、
  cp932（含"大段 ASCII + 少量日文"）、GBK/Big5 简繁区分、EUC-KR、强制编码与粘性
  默认、二进制回退。
- 真实游戏 A/B：`run_game.py sabbat --source games-local/sabbat --fresh` 在
  `steps.json` 去掉 `-readencoding=Shift_JIS` 后 22 步通过、退出码 0，逐帧哈希与
  带参数重跑完全一致（标题后 `6706380745335044163`、`3049334120449192638`，检查点
  `2786980743623322070`）。
- 同一次扫描里 `fgimage/８－秀明/*_info.txt`、`main/imagenamemap.csv` 等原本摇摆的
  素材全部判为 cp932。

## 未验证

- Linux/macOS：候选名按 iconv 约定选取（`cp932`/`gb18030`/`big5`/`euc-kr`/
  `windows-1252`），本机只在 Windows 的 Boost.Locale 上验证过。
- 只验证了 sabbat（日文）与合成样本；没有真实中文/韩文/西欧游戏样本。
- 无 BOM 且几乎不含 NUL 的 UTF-16（纯 CJK）仍然识别不出来，需要 `-readencoding`。

## 备选（未采用）

- ICU `ucsdet` 支持限定候选集，但要引入 30 MB 级依赖。
- Chromium compact_enc_det 同样可限定，但要吞一万多行码表，且面向网页短文本调参。
- 保留 uchardet 只做 GBK/Big5 的仲裁：与其在"大段 ASCII + 少量日文"上继续不可控，
  不如换成可测试的确定性规则。
