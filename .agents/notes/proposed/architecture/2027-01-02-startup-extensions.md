# Android 优先的 TJS 社区插件与启动注入
Status: proposed

## 决策摘要
首发 Android。仅支持从 Git 仓库拉取和本地导入，确认后按游戏启用。内置示例随 APK 发布。
启动器负责安装、配置、排序和生成启动清单。游戏进程按[匹配与排序](2027-01-02-extension-matching.md)及[依赖、数据和资源接口](2027-01-02-extension-contracts.md)确定生效列表。
注入仅发生在启动期，插件可注册运行期事件。不开通运行时注入命令、外部动态库、原生 ABI。不做插件商店、远程目录或后台自动更新。
下文格式、接口、限额及官方插件均为提案，尚未实现。

## 已有基础与最小改动
依据 2027-01-02 的 dirty working tree，基线 `origin/dev`。用 `rg -n 'launchArguments|EXTRA_ARGUMENTS|android:process' platforms/android`
和 `rg -n 'TVPExecuteStartupScript|TVPExecuteStorage|LoadScenario' cpp/core/script` 核对以下入口。
- [Manifest](../../../../platforms/android/app/src/main/AndroidManifest.xml) 目前只有启动器桌面入口，GameActivity 非导出，运行在 `:game`。
- [LauncherActivity](../../../../platforms/android/app/src/main/java/org/github/krkr2/LauncherActivity.kt) 已传递参数数组。
  [GameActivity](../../../../platforms/android/app/src/main/java/org/github/krkr2/GameActivity.kt) 的 `launchArguments()` 经
  [Android 原生入口](../../../../platforms/android/cpp/main.cpp) 交给 `PrepareDesktopLaunch`。首版复用此链路，不依赖 stdio。
- [ScriptMgnIntf.cpp](../../../../cpp/core/script/ScriptMgnIntf.cpp) 已处理补丁、主脚本、回退和后置脚本。
  [ScriptMgnIntf.h](../../../../cpp/core/script/ScriptMgnIntf.h) 有带逻辑文件名和上下文的 `TVPExecuteScript`。
- 只做启动注入需要两个回调。要让插件监听后续脚本，还需在 `TVPExecuteStorage` 增加可选观察器、订阅管理和 TJS 绑定。
  不改 VM、原有 `Plugins.link`、游戏目录或存储搜索顺序。桌面以后可复用同一清单，也可用 stdio 一次性交付。

## 安装来源与更新
- **Git 拉取**。设置 → 插件 → 从 Git 安装。输入公开 HTTPS 仓库地址，可选分支或标签，默认取默认分支。
  首版一仓一插件，根目录使用与本地包相同的清单。应用内 Git 客户端按需拉取，解析为确定的提交，
  直接读取该提交的清单与声明的普通文件，不运行构建脚本、钩子或子模块，不要求用户安装 Git。
- **手动更新**。记录仓库地址、引用和已安装提交。用户点「检查更新」时拉取到独立暂存区，
  展示新旧版本、提交及订阅变化。同版本不同提交也要确认。取消、离线或校验失败保留旧版及原开关。
  本地包通过重新导入更新。不同来源同 ID 不自动接管，须明确确认更换来源。启动游戏不访问网络。
- **本地导入**。系统打开与设置选文件共用下述流程。Git 取出的文件也走同一套清单、限额及来源检查。
1. **外部打开**。新增导出的 `PluginImportActivity`，仅处理 `ACTION_VIEW`、`CATEGORY_DEFAULT`、`content://`。
   主过滤器匹配 `application/vnd.krkr2.plugin+zip`。另设独立过滤器匹配 URI 路径可见的 `.krkplugin` 后缀，
   覆盖 ZIP、通用二进制和无 MIME 情况。不要无条件接管所有 ZIP。只接收可读 URI，忽略外部启动参数和目标游戏。
2. **应用内导入**。[SettingsScreen](../../../../platforms/android/app/src/main/java/org/github/krkr2/SettingsScreen.kt) 增加「插件 → 从文件导入」，
   通过 `OpenDocument` 选择文件，允许所有 MIME，选中后检查包格式。两条路径汇合到同一个导入器和确认页。
3. **确认页**。显示名称、版本、作者声明、启动阶段、订阅范围及风险。明确脚本能访问游戏脚本已有能力。
   用户可取消或导入。导入后默认关闭，进入游戏详情勾选，下一次启动生效。外部打开不得自动执行脚本。
4. **插件页**。按内置、已安装分组，可查看错误、配置、调整加载顺序、停用和卸载。游戏详情支持继承全局、启用、禁用。
   「本次无插件启动」跳过所有扩展，不改持久设置，不禁用游戏原有补丁。运行中安装或更新不改变当前进程。
5. **更新**。同 ID 显示两个版本和来源，用户确认后保留旧版供回退。第三方覆盖后取消原启用状态，需重新确认。
   随 APK 分发的内置插件不可卸载或外部覆盖，允许停用、排序和重置设置，跟随应用更新。身份由安装来源确定。
Android 按 [Intent 数据规则](https://developer.android.com/guide/topics/manifest/data-element) 匹配。
若文件管理器只给不含文件名的 URI 和通用 MIME，无法保证出现 KrKr2。此时走[系统文件选择器](https://developer.android.com/training/data-storage/shared/documents)。
系统决定是否显示选择器，应用负责显示导入确认页。读取授权失效时提示重新选择，不要求解析真实文件系统路径。

## 插件包 v1
暂定扩展名 `.krkplugin`，内容为标准 ZIP。根目录包含 `manifest.json` 和入口文件，均为 UTF-8。
脚本开发者可直接压缩文件后改名。下面是官方示例的最小清单。
```json
{
  "schema": 1,
  "api": 1,
  "id": "examples.script-trace",
  "name": "脚本轨迹",
  "version": "1.0.0",
  "author": "KrKr2",
  "beforeStartup": "main.tjs",
  "events": ["script.begin", "script.end"],
  "settings": { "verbose": { "type": "boolean", "default": false } }
}
```
- 至少一个入口，可同时声明 `beforeStartup` 和 `afterStartup`。ID 为小写 ASCII 点分段，段内允许数字、字母和连字符。
  `schema` 控制包格式，`api` 控制脚本接口。拒绝不支持的版本。设置首批支持布尔、有限范围整数和枚举。
- 首版接受清单、声明的 TJS 源文件和只读资源。包与资源限额见[资源契约](2027-01-02-extension-contracts.md)，另限
  单脚本 1 MiB、清单 64 KiB。拒绝加密、重复名、路径穿越、链接和未声明条目。采用固定内部文件名存储，
  不把 ZIP 条目名直接拼接为落盘路径。参见 [Android ZIP 路径检查](https://developer.android.com/privacy-and-security/risks/zip-path-traversal)。
- 校验完毕后才切换已安装版本。取消、空间不足或进程中断均保留旧版。导入不执行脚本，不长期依赖外部 URI。

## 启动协议与生命周期
启动器按设置页保存的统一顺序合并全局及单游戏配置，在私有目录原子写入每次启动独立的 JSON 快照。
通过 `EXTRA_ARGUMENTS` 传 `--extension-plan <file>`，不把源码塞进 Intent。仅允许启动器内部生成该参数，
拒绝从游戏配置或自定义参数重复指定。宿主限定私有清单目录，启动前一次读完，过期文件由启动器回收。
无启用项时不传参、不注册扩展接口。快照携带关系、匹配条件、安装与修订标识及资源索引，资源本体不计入清单。以下省略可选字段，空源码仅作示意。
```json
{
  "schema": 1,
  "game": { "id": "local-01", "kind": "directory", "entryName": "<GAME>" },
  "plugins": [
    { "id": "examples.script-trace", "name": "脚本轨迹", "version": "1.0.0", "api": 1, "events": ["script.begin", "script.end"],
      "config": { "verbose": false }, "beforeStartup": { "name": "main.tjs", "source": "" } }
  ]
}
```
宿主拒绝重复 ID、未知阶段、非法类型或超限清单（建议 16 MiB、128 个入口）。生成前同样检查，超限提示减少启用项。
在 `TVPInitializeStartupScript` 对象跟踪初始化后完成匹配与[全入口预编译检查](2027-01-02-extension-diagnostics.md)，解析依赖与冲突后按生效顺序执行，无窗口退出判断仍在最后。
```text
beforeStartup(A) → beforeStartup(B)
TVPExecuteStartupScript(onStart)
    patch.tjs → 指定主脚本 → 必要时回退 system/Initialize.tjs → AfterStartup.tjs
afterStartup(A) → afterStartup(B)
```
保留原 `onStart` 和游戏异常处理。回退不重跑前置入口。仅在原函数正常返回且未请求退出时执行后置入口。
后置不保证首帧或 KAG 就绪。

## 插件作者接口 v1
每个插件获得独立的 `extension` 上下文，两阶段共享，避免写入同名全局变量。下表列基础接口，[扩展 API](2027-01-02-extension-contracts.md) 定义依赖、服务、数据与资源访问。
用同一个 TJS 环境以便访问游戏对象。上下文用于组织状态，不能隔离不可信代码。

| 接口 | 约定 |
|---|---|
| `extension.apiVersion`、`extension.id` | 当前 API 版本与插件 ID |
| `extension.game` | 只读快照，含本机游戏库稳定 ID、所选目录或归档的末级名 `entryName`、`kind`、实际配置的 `startupScript`。最后一项由宿主补齐 |
| `extension.config.get(key)` | 读取已合并、校验的设置，未设置取清单默认值 |
| `extension.on(event, handler, filter?)` | 返回订阅令牌，仅允许清单声明的事件。可按 requestedName 精确过滤，省略时监听全部 |
| `extension.off(token)` | 取消本插件订阅，重复调用无副作用 |
| `extension.log(level, message)` | 带插件 ID 和阶段的日志，限制单条长度与频率 |
**怎样判断哪个文件启动了？** 按游戏启用由启动器匹配本机游戏记录。插件进入前置入口即可读取 `game`，
无需等待已经发生的游戏选择事件。目录名不保证唯一，本机 ID 不用于跨设备识别。实际运行文件看下列事件。

| 事件 | 触发点与字段 |
|---|---|
| `script.begin` | 进入带上下文的 `TVPExecuteStorage`，给出 `callId, parentId, requestedName, role, mode`。role 区分 patch、main、fallback、afterPatch、other |
| `script.end` | 同一调用完成或抛错时恰好一次，沿用上述字段，加 `resolvedName, format, status`。格式为 source、bytecode 或 unknown，解析失败时实际名称可空 |
| `scenario.loaded`（后续） | 在 [KAGParserEx.cpp](../../../../cpp/core/script/kag/KAGParserEx.cpp) 的场景加载成功后报告场景名。需单独验证缓存、字符串场景和读档，首版不承诺覆盖自定义解析器 |
- 文件名使用逻辑名，实际名称从已有解析结果提取归档内相对名或末级名，避免暴露绝对路径。启动角色由调用点标记，
  不按文件名猜测。只观察文件脚本调用，包含表达式、嵌套及字节码，不监听所有资源打开或内存字符串执行。
- 在 TJS 线程按插件顺序同步分发，只读通知，不替换源码、不取消执行。分发前复制订阅列表，变更从下次分发开始生效。
  插件入口和回调自身触发的脚本不再派发，避免递归。无订阅时跳过事件构造，不额外读取文件。
- 引擎释放前解除订阅和 TJS 引用。

## 插件报错与恢复
- [错误分级与验收](2027-01-02-extension-diagnostics.md) 规定成功和不匹配写日志，单插件预检失败跳过并合并底部提示，执行异常才使用以下退出弹窗。
- 拉取、导入、清单校验失败在插件页显示具体原因和重试入口，不影响已安装版本。整份启动计划损坏时提供无插件启动，不猜责任插件。
- 仅在明确归属的插件入口或事件回调边界捕获插件异常。立即停止该插件后续分发，在安全点暂停游戏并显示原生弹窗。
  回调错误不覆盖原游戏异常，不触发主脚本回退。只弹首个错误，其余记日志。禁止忽略后继续运行部分修改过的 TJS 环境。
- **弹窗**。「插件『脚本轨迹』运行出错」，显示 ID、版本、阶段或事件、逻辑文件名、可用行号和简短原因。
  提示「本次游戏将结束，未保存的进度可能丢失」。详情可展开，不写入完整源码、配置或本机路径。
- **禁用并退出** 按钮明确标注仅对当前游戏禁用，写入单游戏覆盖，即使全局启用也生效。**仅退出** 保留所有设置。
  两者均返回游戏库，不自动重启。禁止点空白误关闭。共享环境无法可靠热卸载，退出也不能撤销先前写入。
- [GameActivity](../../../../platforms/android/app/src/main/java/org/github/krkr2/GameActivity.kt) 销毁时结束游戏进程。
  宿主先将错误原子写入私有运行目录，再通知 Android 主线程展示。选择后先持久化决定再结束进程。
  启动器恢复时核对本次游戏和启动器留存的启用记录，幂等应用禁用并确认保存后清理记录。写入失败须提示重试，不能宣称已禁用。
- 无法弹窗或进程提前结束时，启动器恢复后展示未处理错误。无明确责任方的崩溃、卡死或游戏自身异常不自动归咎插件，
  仅提供「本次无插件启动」。不能保证原生崩溃时有弹窗。

## 官方示例与交付顺序
| 示例 | 分发 | 用途与依赖 |
|---|---|---|
| 启动报告、[启动提示静音](2027-01-02-extension-inform.md) | APK 内置，默认关闭 | 验证启动日志、配置、临时替换和定时恢复 |
| 脚本轨迹 | 提供源码和可导入的示例包，使用独立的非保留 ID | 用父子调用 ID 记录加载顺序，验证外部导入、过滤和取消订阅 |
| 场景书签 | 后续示例 | 等场景事件可用后通过 `extension.data` 记录最近场景，不修改游戏存档 |
内置包使用相同接口和加载顺序，无额外权限。第一步用启动报告打通 Android 启动和无插件恢复。
第二步用脚本轨迹打通 Git 拉取、本地导入、订阅及错误诊断。第三步用字幕面板验证服务、数据隔离和资源读取，再评估场景、输入和覆盖层。

## 完成条件与风险
- Android 真机和模拟器覆盖冷启动、应用已打开、不同文件管理器、缺失授权、重复导入、取消、损坏包、Git 离线及提交切换、更新失败和卸载。
- 合成游戏覆盖目录与归档、指定主脚本、嵌套、字节码、主脚本失败后回退、双失败、监听器抛错和无订阅路径。
  验证两种退出选择、保存失败、进程提前结束、全局启用时单游戏禁用、每次调用成对通知、无重复前置、原异常不变、执行顺序及无插件基线。确认游戏目录无新增文件。
- 可执行入口仅允许 TJS 源码，加载器不加载 DLL、SO、TPM。共享绑定仍可访问游戏已有能力。事件声明仅控制订阅，
  无法保证系统权限隔离。首版限可信插件，默认关闭。卡死时需结束游戏进程，重启不能撤销先前写入。
- 待决策项为文件后缀、初始包大小限制及首批事件。当前仅完成方案设计，未运行 Android 或引擎测试。
