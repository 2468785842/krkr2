# 受保护 XP3 条目被静默放行密文：现状、方案与最小改动落点

Status: proposed

> **现状（2026-12-13）**：方案 B+ 已实现——`tArchiveItem` 增 `IsProtected`、
> `KRKR2_XP3_PROTECTED=reject|warn|silent`（默认 `warn`）、按归档去重打
> `[archive] protected xp3 entry served as stored (no decoder): …`、严格模式消息带归档名与条目名；
> 单测在 `tests/unit-tests/core/archive/xp3_protected_test.cpp`。`tools/xp3` 对受保护条目
> **只打 warning、默认不拒绝**（工具默认行为未改）。**引擎内解密不在本轮范围**，
> 所以"受保护档能不能跑"这个真问题仍然开着——本页因此留在 `proposed/`。
> 重打包与夹具坑见文末新增两节。

## 结论

`TVPAllowExtractProtectedStorage` 默认 `true` 时，`TVP_XP3_FILE_PROTECTED (1<<31)` 只在**建索引**
时被读一次、且只用于「可选地抛异常」；默认路径既不检查、也不记录、更不解密，`tArchiveItem`
结构里根本没有 flags 字段，这个位在建完索引后**丢失**。于是没有解码器时，受保护文件的
存储字节（通常是密文）被原样交给上层，调用方无法区分「已解密」和「未解密」。

建议 **B+：保留放行（不动默认语义）+ 每归档一次可诊断警告 + 可选严格开关**。理由见 §3：
「挂载时拒绝」是**整档**语义而不是逐文件语义，会同时打断启动目标识别、有 `xp3filter.tjs`
的受保护档，以及「名义置位但内容是明文」的副本（nekopara-vol0 的 `startup.tjs` 正是此类）。

## 1. 全部读写点（grep 可复核）

```
git grep -n 'TVPAllowExtractProtectedStorage' -- . ':!out'
```

| 位置 | 作用 |
|---|---|
| `cpp/core/archive/xp3/XP3Archive.cpp:25` | 定义 `bool TVPAllowExtractProtectedStorage = true;`，**全仓唯一写入点**，没有 extern 声明、没有配置入口 |
| `cpp/core/archive/xp3/XP3Archive.cpp:268-271` | **全仓唯一读取点**：`ReadIndex` 里 `if(!TVPAllowExtractProtectedStorage && (flags & TVP_XP3_FILE_PROTECTED)) TVPThrowExceptionMessage(TVPSpecifiedStorageHadBeenProtected)` |
| `cpp/core/archive/xp3/XP3Archive.h:74` | 位定义 `TVP_XP3_FILE_PROTECTED` |
| `cpp/core/archive/xp3/XP3Archive.h:96-107` | `tArchiveItem` 只有 Name/FileHash/OrgSize/ArcSize/Segments，**没有 flags/IsProtected** ⇒ 位在建索引后不可再查 |
| `cpp/core/msg/script/catalog.json:1125`、`locales/en_us.json:285` | 唯一诊断消息 `TVPSpecifiedStorageHadBeenProtected` = "Specified storage had been protected!"；`zh_cn.json` 无该键（回落英文），且消息**不含归档名/文件名** |

其余 grep 命中都是 C++ 的 `protected:` 访问修饰符，与本题无关。

## 2. 受影响调用链

挂载（每次归档首次被用到，结果进 `TVPArchiveCache`）：

- 启动目标校验 `cpp/core/environ/launch/DesktopLaunch.cpp:103` → `TVPCheckArchive`
- 存档/脚本访问 `cpp/core/base/StorageIntf.cpp:620-644`（`TVPArchiveCache::Get` → `TVPOpenArchive`）、`cpp/core/base/impl/StorageImpl.cpp:273-300`、`cpp/core/base/UtilStreams.cpp:354`
- → `cpp/core/storage/impl/ArchiveRegistry.cpp:20 TVPOpenArchive` → `XP3Archive.cpp:382 Create` → `:163 ReadIndex` → `:268` 上述唯一检查

读取：`XP3Archive.cpp:401 CreateStreamByIndex` → `:413` 内容过滤器（可选）→ `:823 tTVPXP3ArchiveStream::Read` → `:848` 逐块提取过滤器（可选）。

解码器安装（唯一解密入口）：`cpp/plugins/xp3filter.cpp:533 TVPSetXP3FilterScript`（空串会卸载）/
`:568 PostRegistCallback`（读 exe 同目录 `xp3filter.tjs`，存在才安装，`:541-545`、`:562-563`）→
`XP3Archive.cpp:32 TVPSetXP3ArchiveExtractionFilter`；模块由 `cpp/core/plugin/PluginImpl.cpp:147-152`
在 `tvpLoadPlugins()` 里装入，调用点 `cpp/core/environ/Application.cpp:351`（早于 `:365
TVPInitializeStartupScript`，但**晚于** `Initialize()` 与 `TVPExecuteUserConfig()`，也晚于
`DesktopLaunch` 的启动目标校验）。

直接复用同一类的其它入口：`tools/xp3/main.cpp:32`（`tTVPXP3Archive::Create` 解包，同样静默）；
`cpp/core/environ/XP3ArchiveRepack.cpp`（重打包按 `ItemVector` 重写，读不到 flags ⇒ **不能保留保护位**，
会把密文当内容重新打包）。

**默认 true 今天放行的内容**：归档正常挂载、正常枚举；受保护文件按「解段（必要时 zlib）后的存储字节」
返回；`xp3filter.tjs`/TJS 过滤器存在时逐块改写，不存在时原样透传；全程无一行日志。若某文件恰好
存储为明文（如 nekopara-vol0 的 316B 哨兵 `startup.tjs`），则照常可读——t20 看到的就是这个组合。

## 3. 三种方案比较

| 方案 | 行为 | 兼容影响 | 失败模式 |
|---|---|---|---|
| **A 显式拒绝**（默认改 false，或 flags&PROTECTED 即抛） | 建索引时抛 `TVPSpecifiedStorageHadBeenProtected`，归档不可挂载 | 大：(1) 是**整档**语义，有解码器的受保护档也一并不可用；(2) 启动目标校验在 `platforms/{linux,macos}/main.cpp:20-21`、`platforms/android/cpp/main.cpp:96` 的 `PrepareDesktopLaunch` 里跑，**早于** `Application.cpp:351 tvpLoadPlugins()`（解码器由该步的 `xp3filter.dll` 装载），会报 "No startup.tjs in launch target"/"Cannot read launch target"，即使后来能装解码器；(3) 名义置位但内容明文的副本（nekopara-vol0）整档被拒；(4) `tools/xp3` 解包受保护档会直接失败 | 早失败但不可修复：用户看到的是「档案读不了」，且现有消息不含归档名/文件名，仍难定位 |
| **B 放行 + 一次性警告** | 不改默认值；检出受保护条目并在**首次真正读取**且当时无解码器时打一行 warning（含归档名、数量），每归档去重 | 小：只增日志。日志消费方目前只有 `[gpu]`/`[text]` 两类解析器（`tools/trace/*`），单测 `tests/unit-tests/core/archive/headless_runtime.cpp:64-69` 把 `TVPAddLog` 做成空实现，不受影响 | 仍返回密文；上层可能在别处以「脚本语法错误/图片解码失败/游戏自报失败」的样子炸掉，但日志里已有归因线索 |
| **C 维持静默** | 现状 | 无 | 就是 t20 的排查路径：真正原因被一层「游戏自己的哨兵消息」掩盖，跨三个构建复现才排除环境问题 |

补充事实：`TVP_XP3_FILE_PROTECTED` 与「能否解密」是两件事——本仓库的解码器是脚本驱动的
（`xp3filter.tjs`），而 krkrz 生态里还有把解密做进 exe/内建插件（`krkrsteam`、`k2compat` 等）的分发；
本仓库两者都没有，因此方案 A 的「拒绝」并不能换来「该档可用」，只是把静默换成硬失败。

## 4. 是否已有代码依赖「拿到密文」

**没有。** 逐处核对：

- `git grep -n 'TVPAllowExtractProtectedStorage'` → 仅 §1 的 2 处代码。
- `git grep -n 'PROTECTED\|0x80000000' -- tests` → 0 命中；`tests/unit-tests/core/archive/archive_test.cpp`
  与 `tools/xp3/smoke_test.py` 造档时 `info` flags 固定为 0（`struct.pack("<IQQH", 0, …)`），没有 bit31 用例。
- `tools/xp3`：没有引用该开关或该位，只因复用 `tTVPXP3Archive` 而继承静默行为（**行为一致，非依赖**）。
- `cpp/plugins/**`（含 `motionplayer`）：无 archive flag 相关引用；`xp3filter.cpp` 只负责安装过滤器。
- 唯一隐性耦合是 §2 的 `XP3ArchiveRepack`：它按「item 没有 flags」的现状重写归档，加字段后需决定
  「保留保护位」还是「丢弃并警告」。

## 5. 建议方案与最小改动落点

**B+**：默认放行不变；新增可诊断性；严格模式只作为显式开关（CI/排查用）。

| # | 落点 | 改动 |
|---|---|---|
| 1 | `cpp/core/archive/xp3/XP3Archive.h:96-107` | `tArchiveItem` 增加 `bool IsProtected{};`（每条目 +1 字节） |
| 2 | `cpp/core/archive/xp3/XP3Archive.cpp:264-272` | 置 `item.IsProtected`；`TVPAllowExtractProtectedStorage==false` 时保持抛异常，但消息补上归档名与条目名（现消息两者都没有） |
| 3 | `cpp/core/archive/xp3/XP3Archive.cpp:401-421`（或 `:823` 首次 Read） | 读受保护条目且 `TVPXP3ArchiveExtractionFilter == nullptr` 时，按归档去重打一行 warning，例如 `[archive] protected xp3 entry served as stored (no decoder): <archive> > <name> (+N more)`；建议前缀 `[archive]`，避免与既有 `[gpu]`/`[text]` 解析器冲突 |
| 4 | `XP3Archive.cpp:25` | 默认值**不动**；新增环境开关 `KRKR2_XP3_PROTECTED=reject|warn|silent`（默认 warn），只在进程启动早期解析一次。`cpp/core/archive` 不能依赖 `environ/sdl3/EnvSwitch.h`，需要一个 core 侧的小工具函数（`std::getenv` 即可，参考 `environ/platform/Platform_linux.cpp:109`） |
| 5 | `tools/xp3/main.cpp:32-70` | 解包循环里对 `IsProtected` 条目打一行 warning（默认不拒绝，避免把「检查工具」变成「解密工具」）；是否默认拒绝留给 captain 决策 |
| 6 | 新增单测（`tests/unit-tests/core/archive/`） | 造两条 flags=0x80000000 的归档（明文、密文各一），断言：reject 抛、warn 打一行、silent 不打；并断言未受保护归档在三种模式下都无新日志 |

## 6. 需要 captain 决策

1. 接受「默认 warn」带来的日志新增（已核对：现有日志解析器只认 `[gpu]`/`[text]`，单测把日志打成空实现）。
2. `tools/xp3` 是否默认拒绝受保护条目（对使用者更安全，但会改变工具行为）。
3. 是否把「引擎内解密模块」列入兼容路线（`krkrsteam`/`k2compat` 一类）；本 note 只解决可诊断性，
   不解决「受保护档能不能跑」。

## 7. 与 t20 note 的关系

需要在 [t20 的诊断 note](../game-compat/2026-12-12-nekopara-vol0-protected-archive-startup.md) 的
「附带发现 1」处加一句指向本 note（结论已由「建议另立任务」升级为「方案已定、待实现」）；t20 的
判定结论（该副本不能用于真实游戏对拍）不变。

## 实施后的两个决定与两个夹具坑（2026-12-13）

### 重打包：**保留保护位不可实现**（不是取舍）

`XP3ArchiveRepack.cpp` 是按 `tArchiveItem` 逐条重写的，而重打包工具手里只有"条目 + 解段后的
内容"，没有原始的 `xp3filter.tjs` 解码链——所以保护位**无法原样保留**，只能显式丢弃并计数：
`inline constexpr bool TVPXP3RepackDropsProtectionBit = true`（`XP3Archive.h`），丢弃时打一行
`[archive] repack drops protection bit for N entries: <归档>`。原因是两条独立的损失：

- **有解码器时**：重打包的输出是**明文普通归档**（内容已按解码后的字节写出），保护位再置回去
  只会让读取方以为还需要解码一次。功能上等价，但分发形态变了（不再受保护）。
- **无解码器时**：重打包拿到的就是密文，写回去"保护位 + 密文"只是**信号丢失**——
  读取方看不出这份归档曾经受保护，也不会知道内容是密文。

另外 `tools/xp3` **没有重打包路径**（只有解包与列目录），所以这条决定只影响引擎侧的
`XP3ArchiveRepack`（`--repack` 一类入口）。

### 夹具两个坑（造受保护归档时必踩）

1. **子块名是 `adlr` 不是 `adler`**：XP3 的 `File` 条目由 `info`/`time`/`adlr`/`segm` 四个子块
   组成，第 3 个的标签就写 `adlr`（`tests/unit-tests/core/archive/make_fixtures.py` 与
   `tools/xp3/smoke_test.py` 都按这个名字造档）。写成 `adler` 会让引擎在建索引时错位。
2. **`tTVPArchive` 只能用 `Release()` 归还**：它是引用计数对象，`delete` 会破坏计数器；
   夹具里所有 `tTVPXP3Archive::Create` 出来的对象都在作用域末尾 `Release()`
   （`xp3_protected_test.cpp` 的注释与用例都按这条写）。

## 风险与回退

- 若最终选择默认拒绝：必须保留环境开关并写进 docs；上线前要在 2–3 个真实受保护副本上验证启动目标
  识别（`DesktopLaunch.cpp:103`）不被误伤。
- 若继续维持静默：t20 那类「症状与根因相隔一层」的排查成本会复现，且新成员拿不到任何线索。
- 警告去重必须按归档而非按文件，否则解包/遍历场景会刷屏。

## 证据来源

提交 `112786e0`（干净工作树，仅本 note 之外无改动）上执行的 grep 清单见 §1/§4；行号以该提交为准。
t20 的实测（1182/1183 条目置位、1181 个哈希名密文条目、316B 明文哨兵）见其 note 与 `out/t20/`。
