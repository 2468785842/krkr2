# 插件对脚本可见性：VFS 虚拟条目与模块名归一

Status: implemented — 虚拟条目与模块名归一生效；动态链接已撤回

## 问题

内建插件只存在于静态注册表（`ncbAutoRegister::_internal_plugins`），脚本侧的文件查询
接口（`Storages.isExistentStorage`、`getPlacedPath`、目录列举）看不到它们。KAG 的
`CanLoadPlugin()` 正是按文件是否存在判定，于是缺 `plugin/` 目录时 `motion.tjs` 不加载、
`.psb` 被当普通图片读取而失败、立绘层为空。

同时模块名硬编码 `xxx.dll`，其它平台的物理产物是 `.so`，`Plugins.link` 的写法在平台间
没有统一入口。

## 已实施

### 1. 模块名归一（`TVPGetPluginModuleId`）

`cpp/core/plugin/PluginImpl.cpp`。脚本可见 id 永远是 `xxx.dll`（游戏硬编码
`Plugins.link("psbfile.dll")`），物理名按平台。归一只剥离已知后缀集合
（`.dll.so` / `.dll.tpm` / `.tpm` / `.dll` / `.so`）与 Android 的 `lib` 前缀，
`foo.bar` 这类多段主名保留，不做"按最后一个点切"。

`fstat.dll`、`FSTAT.DLL`、`fstat`、`libfstat.so`、`fstat.dll.so` 都归一为 `fstat.dll`。

### 2. 虚拟存储条目

`cpp/core/storage/StorageIntf.{h,cpp}` 新增 `TVPRegisterVirtualStorageFile` /
`TVPIsVirtualStorageFile` / `TVPGetVirtualStorageFilesAt` / `TVPClearVirtualStorageFiles`。
表是通用设施，不含插件语义：键为规范化并小写后的全名，锁用独立临界区。

接入的网关：

| 网关 | 行为 |
|---|---|
| `TVPIsExistentStorageNoSearchNoNormalize` | 媒体返回 false 后查虚拟表 |
| `TVPGetLocallyAccessibleName` | 虚拟条目返回空串，使 `TVPGetLocalName` 抛错而不是给出假路径 |
| `TVPGetListAt` | 合并目录下的虚拟条目 |
| `tTVPFileMedia::Open` | **不改**——虚拟条目没有内容，打开失败是正确语义 |

旁路列举接口（不走存储层）单独合并同一份数据：

- `cpp/plugins/dirlist.cpp`：`getDirList` 追加虚拟条目；纯虚拟目录不再因
  `TVPGetLocalName` 抛异常。
- `cpp/plugins/fstat/main.cpp`：`dirlist`/`dirlistEx` 追加虚拟条目（`size`/时刻报 0）、
  `isExistentDirectory` 对纯虚拟目录返回存在。

### 3. 注册来源

`ncbAutoRegister::EnumModules()` 暴露已注册模块名；
`TVPLoadInternalPlugins()` 在 `AllRegist()` 之后把它们注册为
`<项目目录>plugin/<id>` 并清缓存。

不把虚拟条目塞进 auto path：原版 auto path 不含 `plugin/`，裸名
`isExistentStorage("fstat.dll")` 本来也是 false。只承诺显式 `plugin/<id>` 可见，
与真实同名文件不会互相遮蔽。

## 验证

引擎 `out/windows/debug/bin/krkr2/krkr2.exe`（Windows Debug + 软件渲染）。

**不含 `plugin/` 目录的副本**（`run_game.py nekopara-vol0`，manifest 已移除
`copy_dirs`）：

- `Storages.isExistentStorage("plugin/emoteplayer.dll")` → 1
- `Storages.isExistentStorage("plugin/psbfile.dll")` → 1
- `Storages.isExistentStorage("plugin/notbuilt.dll")` → 0（未内建，正确失败）
- `Storages.getPlacedPath("plugin/emoteplayer.dll")` → 实际虚拟路径
- `getDirList("plugin/")` → 29 个条目
- 插件加载日志：内建的全 `Success`，`layerExImage.dll`/`extrans.dll` 等未内建的正确 `Failed`
- 正篇首场景 `start.ks:18`，节点树构建 3422 次（立绘渲染中）
- 区域哈希 `8a8e508f…`，与带 `plugin/` 复制时**完全一致**

`steps.json` 记录的检查点哈希 `563a04d2…` 与当前构建不符，这是既有差异
（README 已注明需按构建重采），本次改动前后取值相同，不构成回归。

## 动态链接：已撤回

曾按"引擎编成共享库 + 插件各自 SHARED + 运行时 dlopen"实现，Windows 上打通到
引擎 DLL 与全部插件成功链接，但为了导出 core 符号需要从静态归档生成 37000+
行的 `.def`，并且牵出多处历史遗留的反向依赖（`core_environ` 引用
`TVPSetXP3FilterScript`、psbfile 复用 xp3filter 的 `CBinaryAccessor`、
motionplayer 依赖 psbfile 的 C++ 符号），收益与改动面不匹配，已整体回退。

若将来重启，起点是这些已确认的事实：

- MSVC 的 `WINDOWS_EXPORT_ALL_SYMBOLS` 只扫目标自身源文件，**不覆盖**
  `WHOLE_ARCHIVE` 链入的静态库，必须显式给 `/DEF`。
- `dumpbin /SYMBOLS` 里已定义符号是 `SECT...` 段，未定义是 `UNDEF`；`notype ()`
  会让按空格切段的正则失效，需按 `SECT/TEXT/DATA` 定位。
- `.def` 不能出现含 `=` 的符号名（会被当别名语法），也不能导出删除析构
  （`??_G`/`??_E`，触发 LNK4102）。
- 反向依赖清单见上，先反转这些方向再谈动态化。
