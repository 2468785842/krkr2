# Android 插件依赖、数据与资源接口
Status: proposed

## 问题与依据

插件需要共享功能、保存自己的状态并携带图片和字体。只靠手动排序无法保证服务可用，更新安装目录也可能丢失用户数据。
本文补充[总体提案](2027-01-02-startup-extensions.md)，以下字段、限额、路径及 TJS 接口均为设计，尚未实现。

依据 2027-01-02 的 dirty working tree，基线 `origin/dev`。用 `rg -n 'TVPRegisterStorageMedia|TVPCreateStream' cpp/core/storage`
和 `rg -n 'TVPGetPlacedPath|TVPCreateStream' cpp/plugins/addFont.cpp cpp/core/visual/font/FontImpl.cpp` 核对接入点。
[StorageIntf.h](../../../../cpp/core/storage/StorageIntf.h) 提供媒体登记与流接口，
[addFont.cpp](../../../../cpp/plugins/addFont.cpp) 先解析存储名，[FontImpl.cpp](../../../../cpp/core/visual/font/FontImpl.cpp) 会打开字体流。
[GameLibrary.kt](../../../../platforms/android/app/src/main/java/org/github/krkr2/GameLibrary.kt) 已区分应用文件和缓存。
这些事实支持下述接入方向，图片和字体的端到端行为仍需实测。

## 一份可评审的 manifest.json

下面的字幕插件消费文本服务，允许另一个插件提供可选词典。资源键供脚本使用，值为包内文件名。

```json
{
  "schema": 1,
  "api": 1,
  "id": "examples.captions",
  "version": "1.3.0",
  "name": "字幕面板",
  "afterStartup": "main.tjs",
  "dependencies": { "examples.text": ">=1.2.0 <2.0.0" },
  "optionalDependencies": { "examples.dictionary": ">=1.0.0" },
  "conflicts": ["examples.legacy-captions"],
  "resources": {
    "panel": "assets/panel.png",
    "font": "assets/captions.ttf",
    "labels": "assets/labels.json"
  }
}
```

三个关系字段和 `resources` 均可省略。插件版本采用三个十进制整数，按数值逐段比较，禁止前导零和预发布后缀。
范围仅支持精确版本、`>=` 下界、`<` 上界及二者以空格组合，拒绝空区间和其他语法。版本按包清单判断，Git 提交用于识别内容。
拒绝自引用、重复键及同一 ID 出现在多类关系中。安装允许缺依赖，确认页展示缺项、冲突及升级会影响的其他插件。

## 解析流程与冲突处理

1. 启动器保存用户顺序和每个游戏的开关，预览依赖调整原因。缺少依赖时可跳转本地导入或 Git 安装。
   已安装但关闭的依赖可由用户确认后一并启用。禁止根据第三方清单自动拉取、启用或停用插件。
2. 宿主根据启动快照完成[静态匹配](2027-01-02-extension-matching.md)、声明资源检查与[全入口预检](2027-01-02-extension-diagnostics.md)。
   只在通过项之间解析关系。按 ID 一次只选已安装的当前版本，不在启动时切换旧版。预览与最终结果不同时显示具体原因。
3. 必需依赖缺失、关闭、版本不符、未匹配、预检失败或阶段不可用时跳过依赖方，沿依赖链传递并记录根因。
   例如 A 依赖 B、B 依赖 C，若 C 失败，显示 A → B → C。必需环整组跳过，其余插件继续。
4. 任一方声明冲突即双向生效。设置页让用户明确选择保留哪一项，取消保持原配置。
   若本次仍有未解决的冲突，同时跳过冲突双方，再传播必需依赖缺失。冲突对按同一候选快照一次收集，避免遍历顺序改变结果。
5. 依赖方有前置入口时，提供方须有前置入口。仅有后置入口的依赖方可使用已完成前置或本阶段排在前面的提供方。
   可选边仅在版本和阶段合适时加入，按用户顺序、再按 ID 处理，形成环就舍弃该边并记录原因，不阻止使用方。
6. 按提供方指向使用方构图。每次从入度为零的插件中取用户顺序最靠前者，同位按 ID，生成唯一生效顺序。
   两个阶段及事件分发共用结果，不改持久偏好。拖动到依赖之前时提示「需要先加载文本服务」。冲突无法用排序解决。
7. 设置页停用、卸载或回滚前列出受影响插件。允许取消或确认继续，其他项保留开关，下次启动重新计算。
   被阻止的插件计入一次底部汇总，详情区分根因与受影响项。执行后异常仍按严重错误处理，不在运行中重排。

## TJS 依赖与服务接口

以下句柄均挂在当前插件的 `extension` 上，按本次实际关系检查调用。未声明的依赖不可查询或调用。

| 接口 | 返回与约束 |
|---|---|
| `dependencies.has(id)` | 已选中该依赖边且提供方已完成当前所需阶段才为真。可选依赖被舍弃时为假 |
| `dependencies.version(id)` | 可用时返回插件版本字符串，否则返回 TJS 的 `void` |
| `services.provide(name, handler)` | 在入口中登记本插件的同步处理函数，按提供方 ID 隔离名称，入口成功后可见，重名拒绝 |
| `services.has(id, name)` | 依赖可用且服务已登记时为真。单纯的加载先后关系不保证具体服务存在 |
| `services.call(id, name, request)` | 在 TJS 线程调用提供方处理函数，传一个值，返回下述结果。禁止递归进入调用链中已有的服务 |

服务只传递可表示为 JSON 的值，按值复制，不传原生对象、闭包或可写引用。限制单次请求、响应各 256 KiB，深度 32。
服务不可用返回 `UNAVAILABLE`，递归返回 `REENTRANT`。处理函数抛错归属提供方，保留调用链并仅弹一次严重错误。
提供方应在使用方所需阶段前登记服务。可选服务缺失时示例直接使用默认词典。退出时先停止分发，再逆序释放服务和引用。

## 应用私有目录与生命周期

以下均为逻辑布局。宿主生成不含路径字符的安装标识、修订标识和游戏库 ID。安装标识绑定经确认的来源与插件 ID。

| Android 相对目录 | 所有者及用途 |
|---|---|
| `filesDir/extensions/packages/<install>/<revision>/` | 启动器写入，安装后只读，保存当前版、回退版及运行中引用的版本 |
| `filesDir/extensions/config/<install>/` | 启动器维护全局设置和单游戏覆盖，TJS 只读 `config.get(key)` |
| `filesDir/extensions/data/<install>/shared/` | 本插件跨游戏共享的持久文件，如用户词典 |
| `filesDir/extensions/data/<install>/games/<gameId>/` | 单游戏持久文件，如场景书签，游戏改名不应改变库 ID |
| `cacheDir/extensions/<install>/<gameId>/` | 可重新生成的缓存，随时可能丢失 |

- 同来源更新保留设置和数据。切换来源分配新安装标识，不自动继承原数据。仅凭同名 ID 不允许接管。
  本地包无法证明作者身份，覆盖时明确提示是否信任新包读取已有数据，默认使用新空间。内置 ID 仍受保护。
- 回滚只切换程序和资源，不能还原用户数据。插件应在数据中保存格式版本，发现较新格式时拒绝覆盖并提示。
  设置页提供清缓存、清当前游戏数据、清全部数据三个独立操作，标明范围并确认。卸载默认保留设置和数据，可另选彻底删除。
- 游戏运行时固定修订，更新写入新目录。卸载、清理和回收旧版等破坏性操作延迟至引用释放，异常退出后下次启动核对。
  首版同一安装空间只允许一个游戏进程写入，其他进程写入返回 BUSY。无稳定游戏 ID 时游戏级数据和缓存均返回 NO_GAME，不回退到共享目录。

## TJS 数据接口

`extension.data` 默认指当前游戏，`extension.shared` 指共享区，`extension.cache` 指缓存，三者采用相同方法。
下表中标记为结果的调用返回 TJS Dictionary。成功为 `ok=true` 和 `value`，失败为 `ok=false`、稳定的 `code` 与可读的 `message`。
成功写入和删除的值为 `true`。预期的缺文件、配额或 I/O 错误不直接弹窗。服务调用与资源读取复用该格式。

| 方法 | 结果的值 |
|---|---|
| `exists(path)`、`list(dir)` | 是否存在、按名称排序的直接子项数组，空目录参数代表根 |
| `readText(path)`、`writeText(path, text)` | UTF-8 字符串、写入结果 |
| `readJson(path)`、`writeJson(path, value)` | JSON 值与 TJS 字典、数组等互转，拒绝循环、非有限数和不可表示的类型 |
| `readBytes(path)`、`writeBytes(path, bytes)` | TJS Octet、写入结果 |
| `remove(path)`、`usage()` | 删除单个文件、返回该配额组的已用与上限字节数，不提供递归删除 |

路径仅允许当前句柄下的相对文件名，拒绝绝对路径、空段、点段、反斜线、URI、归档分隔符和链接越界。
写入自动创建父目录，在同目录临时写完再原子替换，失败保留旧文件。建议每插件持久数据合计 32 MiB、缓存合计 16 MiB，
单次读写 4 MiB，按实际字节计。错误码包括 `NOT_FOUND`、`INVALID_PATH`、`INVALID_DATA`、`NO_GAME`、`QUOTA`、`TOO_LARGE`、`IO`。
首版同步调用，避免逐帧读写。只约束新接口，不能保证共享 TJS 环境中其他原生绑定也受此限制。

## 包内资源与加载

- Git 和 ZIP 均以清单的 `resources` 映射为准。仅接受 `assets/` 下声明的普通文件，键使用小写字母、数字、短横线或下划线。
  首批支持 PNG、JPEG、TTF、OTF、UTF-8 TXT 和 JSON。安装时检查类型、文件头或文本编码、冲突路径和实际读取量，
  不把资源作为脚本入口或本地模块。建议 ZIP 输入 64 MiB、展开或 Git 选取文件合计 96 MiB、单资产 32 MiB、最多 256 项。
- 快照传受控的安装与修订标识及资源索引，不嵌入二进制和绝对路径。宿主核对安装记录后固定只读版本。
  引入只读存储媒体，由 `extension.resources.resolve(key)` 产生带修订标识和后缀的逻辑存储名。
  只解析当前运行已登记的资源，禁止写入，不加入游戏自动搜索路径。关闭前保持流与字体有效至消费者释放。
- `resources.has(key)` 返回布尔值，`resources.list()` 返回排序后的键。下列均返回结果对象：
  `stat(key)` 返回类型和字节数，`readText(key)`、`readJson(key)`、`readBytes(key)` 沿用相应读接口与限额，
  `resolve(key)` 返回存储名。大图和字体走流式读取路径，避免整份复制到 TJS。未知键返回 `NOT_FOUND`。
- 示例读取 labels 的 JSON，用 panel 的存储名调用 `Layer.loadImages`，用 font 的存储名验证内建 addFont 链路。
  声明资源在启动前缺失时整插件跳过。运行中读失败返回错误供插件降级。资源名不得用于读取其他插件的可写数据。

## 实施顺序与验收

1. 用相同清单语料核对 Android 预览和宿主最终排序，覆盖版本边界、传递缺失、双向冲突、必需环、可选环、阶段及同一事件的顺序。
2. 合成两个服务插件验证前后阶段可用性、递归拒绝、错误归因和退出释放。验证两个游戏同名文件隔离、共享区、断写、满盘、配额和来源切换。
3. 用同一 Git 与 ZIP 示例在 Android 验证图片显示、字体注册、文本读取、旧进程更新期间继续读旧资源、重启读新版及无游戏路径污染。
4. 实测资源解码内存、同步读写耗时和存储名规范化。上述容量是首版建议值，待设备验证。字体和图片消费者未通过验证前不承诺格式兼容。
