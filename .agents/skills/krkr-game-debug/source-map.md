# 功能模块对照：krkr2 与 KiriKiri Z

用途：遇到"这个功能在原版是怎么做的"时，先在这张表里找到 krkr2 和 KiriKiri Z 各自的源码位置，
再按 [SKILL.md](SKILL.md) 的顺序去读。所有路径都已核对存在。

- **krkr2** 一栏相对仓库根。
- **KiriKiri Z** 一栏相对 `external/krkrz/`（git submodule，固定在提交 `fd5c4baa`）。
  结构体布局、字段偏移、枚举顺序和函数签名以 Z 源码为准，不手填、不靠逆向反推。

## 先了解结构差异

两个仓库的目录组织不同，直接按 krkr2 的目录名去 Z 里找会找不到：

- Z 把与平台相关的实现放在 `base/win32/`、`sound/win32/`、`visual/win32/` 下；
  krkr2 把它们拆到 `cpp/core/<模块>/impl/`、`cpp/core/sound/backend/` 等目录，并让平台差异由
  `cpp/core/host/sdl3/` 的宿主提供。
- krkr2 多了 `cpp/core/input/`（与图形后端无关的共享输入状态）、`cpp/core/imageops/`（独立的 CPU
  图像算法）和 `cpp/core/host/`（SDL3 宿主），Z 里没有对应的单一目录。
- Z 把插件接口和 `tp_stub` 的内容直接放在 `base/` 下；krkr2 的内建插件是静态编译的，
  见 `plugin-api` 技能。

## 对照表

| 功能 | krkr2 | KiriKiri Z |
|---|---|---|
| TJS2 编译与执行 | `cpp/core/tjs2/` | `tjs2/` |
| TJS2 语法文件 | `cpp/core/tjs2/bison/tjs.y` | `tjs2/bison/tjs.y` |
| 脚本加载、启动脚本 | `cpp/core/script/` | `base/ScriptMgnIntf.cpp`、`base/win32/` |
| 存储接口 | `cpp/core/storage/StorageIntf.cpp` | `base/StorageIntf.cpp` |
| 存储介质实现 | `cpp/core/storage/` | `base/` |
| 归档（XP3、ZIP、7z、TAR） | `cpp/core/archive/` | `base/` |
| `System` 类 | `cpp/core/system/impl/SystemImpl.cpp` | `base/win32/SystemImpl.cpp` |
| 文本流与编码识别 | `cpp/core/storage/text/TextStream.cpp`、`cpp/core/storage/text/TextEncoding.cpp` | `base/TextStream.cpp` |
| 系统初始化 | `cpp/core/system/impl/SysInitImpl.cpp` | `base/win32/SysInitImpl.cpp` |
| 插件加载、`Plugins` 类 | `cpp/core/plugin/PluginImpl.cpp` | `base/win32/PluginImpl.cpp` |
| ncbind | `cpp/core/plugin/ncbind.hpp` | Z 里没有同名文件 |
| `Layer`、`Font` | `cpp/core/visual/layer/LayerIntf.cpp`、`cpp/core/visual/layer/LayerImpl.cpp` | `visual/layer/LayerIntf.cpp` |
| `Window` | `cpp/core/visual/window/WindowImpl.cpp` | `visual/window/WindowIntf.cpp`、`visual/win32/` |
| `Bitmap` | `cpp/core/visual/image/BitmapIntf.cpp` | `visual/image/BitmapIntf.cpp` |
| `Rect` | `cpp/core/visual/layer/RectItf.cpp` | `visual/layer/RectItf.cpp` |
| `Timer` | `cpp/core/utils/impl/TimerImpl.cpp` | `utils/impl/TimerImpl.cpp` |
| `AsyncTrigger`、事件 | `cpp/core/event/EventIntf.cpp` | `base/EventIntf.cpp` |
| `Debug` | `cpp/core/utils/impl/DebugImpl.cpp` | `utils/DebugIntf.cpp` |
| `WaveSoundBuffer` | `cpp/core/sound/backend/WaveImpl.cpp` | `sound/win32/` |
| KAG 解析器 | `cpp/core/script/kag/` | Z 里没有：KAGParser 是独立的插件 |

## 这张表没有覆盖的

- **KAG3 的系统脚本**不在两个仓库里，来源是 `krkrz/kag3`（缓存于 `.docs-cache/kag3/`）。
  见 `kag-syntax` 技能。
- **第三方插件**（extrans、layerEx 系列等）的原始来源见 `docs/reference/plugins.md` 和
  `docs/reference/plugin-parity.md`；它们的行为对照以那里为准。

## 找不到对应项时

1. 在 Z 里按文件名或类名搜索，不要按 krkr2 的目录名猜。
2. 确认该功能是否属于宿主或平台层。krkr2 的宿主在 `cpp/core/host/sdl3/`，Z 的在
   `environ/win32/`，两者的实现方式不同，只能对照语义，不能逐行对照。
3. 仍然找不到时，这个功能可能是 krkr2 新增的（例如 `cpp/core/imageops/`），原版没有对应实现。
   此时不要声称"与原版一致"，按 [SKILL.md](SKILL.md) 用对照工具实测。
