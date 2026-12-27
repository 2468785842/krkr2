# PackinOne 存档数据包兼容原版 TJS/ns0 与 TJS/4s0 容器

Status: implemented

## 问题

预览版 3 的反馈中，PackinOne 存档游戏能正常读取已读文本与已解锁 CG，但读取存档失败。
前一次实现（[存档与 FPS 叠加层修复](2026-12-25-tenma-reboot-save-fps.md)）把
`Scripts.saveDataPack` 写成 `数据库 JPEG + KBAD100`、`loadDataPack` 只查 `KBAD100`，
`makeDataPackDigest` 返回 FNV 十六进制字符串；而零售版游戏的 `others/PackinOne.dll`
内嵌 `tjsDataPack`，存档使用 `TJS/ns0` / `TJS/4s0` 容器，带缩略图时容器嵌在 JPEG APP11
分段（或 PNG `tjSs` 块）中，因此已有原版格式存档无法被读取，新建存档也不能与原版互换。

## 已知事实与证据

- 从 `<GAME_ROOT>/data.xp3` 解出的 `others/PackinOne.dll`（只读分析，产物在 `out/`）
  含有 `tjsDataPack.dll`、`variantarchive.cpp`、`stb_image_write.h`、`tjSs`、
  `TJS/`/`TJS\` 魔数以及 `nocheck/bigendian/compress/cryptmode/seed/outeriv/comment/checkfail`
  选项名；说明真正实现的是 `tjsDataPack` 而非 `Dictionary.saveStruct`。
- 参考容器格式（由原 DLL、公开逆向资料与本仓库独立实现交叉核对）：
  - 16 字节头 `"TJS/"`（大端为 `"TJS\\"`）+ `"ns0\0"` 或 `"4s0\0"` + u32 seed +
    u16 cryptmode + u16 ivlen + iv（字符串 IV 存 UTF-16LE 并含结尾 NUL）；
  - `4s0` 体先按 4096 字节帧做 raw-block LZ4（`[u16 长度][块]`），再按 cryptmode 1–6
    做 ChaCha（keyed BLAKE2s-256，XXH32 nonce，块内 xorshift 扩展）；
  - `ns0` 值流：值标签字节 + 由 seed 驱动的校验字节，末尾 4 字节小端校验字；
    类型 `0x00 void`、`0x01 null object`、`0x02 string`、`0x03 octet`、`0x04 i64`、
    `0x05 f64`、`0x81 array`、`0xC1 dictionary`（字典键按 UTF-16 排序）；
  - 原版存档 JPEG 在扫描数据之后插入 APP11（`FF EB`，16 KiB 分段，`FF`→`FF 00`），
    可选 COM 注释，再以 `FF D9` 收尾；PNG 在 IEND 前插入 `tjSs` 块（可选 `iTXt`）；
  - `Scripts.makeDataPackDigest(subject, seed, key[, alg])`：对 big-endian `ns0` 序列化
    的值流（subject 后 key，校验字节为 0，无末尾校验，字典键排序）做 XXH32 返回整数；
    `alg=1` 为 8 字节 BLAKE2s 整数。
- 独立探针：subject 为 `%["id"=>"probe","core"=>%["storeTime"=>1,"name"=>"あ"],
  "list"=>[1,2,<% 01 02 %>]]`、seed=7、key="probe" 的摘要为 `882327524`，与参考原版探针值一致。
- 本仓库旧行为（预览 3）：`SaveDataPack` 忽略 digest、写 JPEG + `KBAD100`；`LoadDataPack`
  只搜 `KBAD100`；`MakeDataPackDigest` 返回 16 位 FNV 字符串；`MakeDataPackThumb` 未处理 `kdt`。
- 本地使用原版引擎产出的两段公开参考数据（无变换 `ns0` 与 `4s0` LZ4+ChaCha1，未入库）验证，
  本实现均解出 `probe,1,あ,1,2,2`；只作本地校验，未复制外部代码。

## 修复

- 新增 `cpp/plugins/packinone_datapack.{h,cpp}`（纯 C++/STL，不依赖 TJS 运行时）：
  - `EncodeTjsDataPack` / `DecodeTjsDataPack`：`TJS/ns0`/`TJS/4s0` 编解码、seed 校验字节、
    末尾校验、LZ4 帧、ChaCha cryptmode 1–6、big-endian 与 `nocheck/outeriv` 选项；
  - `MakeDataPackDigest`：XXH32/8 字节 BLAKE2s 两种算法；
  - `AttachDataPackToImage` / `FindTjsDataPack`：JPEG APP11 与 PNG `tjSs` 读写、注释；
  - 复用已有 `lz4` 与 `xxhash` 依赖（`cpp/plugins/CMakeLists.txt`）。
- `cpp/plugins/packinone.cpp`：
  - `tTJSVariant` ↔ `DataPackValue` 转换（Dictionary 键排序、隐藏成员跳过、循环/深度保护）；
  - `SaveDataPack` 按 digest 的 `seed/compress/cryptmode/iv/outeriv/comment/bigendian` 输出，
    缩略图为 Octet 或文件名字符串时写入 APP11/PNG 缩略图，无缩略图时写裸容器；
  - `LoadDataPack` 读取新容器（含原版 APP11/PNG 缩略图、以及 `outeriv`/`nocheck` 与
    `checkfail/bigendian/compress/cryptmode/seed/iv` 回填），并保留 `.pbd` 与旧
    `JPEG + KBAD100` 存档的 `KBAD100` 读取回退；
  - `makeDataPackThumb` 对 `kdt` 返回 void（无缩略图），其余保持 JPEG/PNG 输出；
  - `saveDataPack` 仍返回 1/0，`loadDataPack` 失败返回错误码，保持既有脚本调用约定。
- 文档同步：`docs/reference/plugin-parity.md`、`.agents/skills/plugin-api/plugins.md`、
  `tests/README.md`。

## 验证

- 构建：MSVC x64 Debug，`cmake --build --preset windows-debug --target packinone_tests`、
  `cmake --build --preset windows-debug --target krkr2` 均退出 0。
- 单测：`ctest --test-dir out/windows/debug -R "TJS/|check word|makeDataPackDigest|IV strings|JPEG APP11|PNG tjSs|FindTjsDataPack|big-endian containers" --output-on-failure --no-tests=error`
  9/9 通过（值类型往返、ns0/4s0 各 cryptmode、大端、校验失败/nocheck、摘要参考值、
  APP11 大包分段与覆写、PNG tjSs、旧尾部布局、IV 字符串）。
- 引擎级 TJS 往返：临时无头场景调用 `Plugins.link("PackinOne.dll")`，
  `saveDataPack`（digest `compress=1,cryptmode=1,iv="kiri",seed=12345`，JPEG 缩略图）→
  `loadDataPack` 返回 `id/core/list` 一致、`exists=1`，文件为 JPEG+APP11 内含 `TJS/4s0`。
- 真实游戏无头回归：`python tests/smoke/core/run_steps.py tenma-reboot --engine
  out/windows/debug/bin/krkr2/krkr2.exe --game-root <私有副本> --purge-savedata` 25/25 通过；
  生成存档 47653 字节，JPEG 内含两个 APP11 分段（偏移 23811、40377），`TJS/` 位于
  分段内、无 `KBAD100`；`Scripts.loadDataPack` 返回 Object。
- 读档探针：新格式存档与旧版 `JPEG + KBAD100` 存档分别经标题「读取存档」确认后都回到
  `start.ks:32`；旧存档回退路径未被破坏。
- 未验证：Android 真机读取原版 Windows/Kirikiroid2 已有存档；真实 `4s0` 多模式存档样本；
  PNG 缩略图在真实游戏中的显示；`SliceLayer` 及其他 PackinOne 捆绑模块仍未实现。
