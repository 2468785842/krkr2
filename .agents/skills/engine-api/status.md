# 内置类状态汇总
<!-- 由 tools/gen-api-docs.py 生成，勿手改；补充请写 overrides/{cls}.md -->

状态一栏的含义：

- **已实现 / 已验证**：只在 `overrides/<类名>.md` 里写明时才出现，并且必须附证据。
- **部分实现**：overrides 里写明，并说明哪一部分没有做。
- **未实现**：overrides 里写明。
- **未验证**：默认值。表示没有做过运行时验证，**不表示没有实现**。
- **手册未记载**：在吉里吉里2 的手册里找不到这个成员的页面。这类成员的用法只能看源码。

## 总数

| 状态 | 成员数 |
|---|---|
| 已实现 | 0 |
| 部分实现 | 1 |
| 未实现 | 0 |
| 已验证 | 1 |
| 未验证 | 792 |
| 手册未记载 | 301 |

共 33 个类、794 个成员。

## 按类

| 类 | 成员数 | 已实现 | 部分实现 | 未实现 | 已验证 | 未验证 | 手册未记载 |
|---|---|---|---|---|---|---|---|
| [Array](classes/Array.md) | 24 | 0 | 0 | 0 | 0 | 24 | 24 |
| [AsyncTrigger](classes/AsyncTrigger.md) | 6 | 0 | 0 | 0 | 0 | 6 | 0 |
| [BasicDrawDevice](classes/BasicDrawDevice.md) | 6 | 0 | 0 | 0 | 0 | 6 | 6 |
| [Bitmap](classes/Bitmap.md) | 20 | 0 | 0 | 0 | 0 | 20 | 20 |
| [BitmapLayerTreeOwner](classes/BitmapLayerTreeOwner.md) | 37 | 0 | 0 | 0 | 0 | 37 | 37 |
| [CDDASoundBuffer](classes/CDDASoundBuffer.md) | 15 | 0 | 0 | 0 | 0 | 15 | 0 |
| [Clipboard](classes/Clipboard.md) | 3 | 0 | 0 | 0 | 0 | 3 | 1 |
| [Date](classes/Date.md) | 18 | 0 | 0 | 0 | 0 | 18 | 18 |
| [Debug](classes/Debug.md) | 16 | 0 | 0 | 0 | 0 | 16 | 7 |
| [Dictionary](classes/Dictionary.md) | 8 | 0 | 0 | 0 | 0 | 8 | 8 |
| [Exception](classes/Exception.md) | 1 | 0 | 0 | 0 | 0 | 1 | 1 |
| [Font](classes/Font.md) | 22 | 0 | 0 | 0 | 0 | 22 | 5 |
| [ImageFunction](classes/ImageFunction.md) | 13 | 0 | 0 | 0 | 0 | 13 | 13 |
| [KAGParser](classes/KAGParser.md) | 26 | 0 | 0 | 0 | 0 | 26 | 3 |
| [Layer](classes/Layer.md) | 150 | 0 | 1 | 0 | 0 | 149 | 16 |
| [Math](classes/Math.md) | 27 | 0 | 0 | 0 | 0 | 27 | 27 |
| [MenuItem](classes/MenuItem.md) | 22 | 0 | 0 | 0 | 0 | 22 | 3 |
| [MIDISoundBuffer](classes/MIDISoundBuffer.md) | 16 | 0 | 0 | 0 | 0 | 16 | 0 |
| [Pad](classes/Pad.md) | 25 | 0 | 0 | 0 | 0 | 25 | 1 |
| [PassThroughDrawDevice](classes/PassThroughDrawDevice.md) | 7 | 0 | 0 | 0 | 0 | 7 | 7 |
| [PhaseVocoder](classes/PhaseVocoder.md) | 6 | 0 | 0 | 0 | 0 | 6 | 6 |
| [Plugins](classes/Plugins.md) | 3 | 0 | 0 | 0 | 0 | 3 | 0 |
| [RandomGenerator](classes/RandomGenerator.md) | 7 | 0 | 0 | 0 | 0 | 7 | 7 |
| [Rect](classes/Rect.md) | 20 | 0 | 0 | 0 | 0 | 20 | 20 |
| [RegExp](classes/RegExp.md) | 18 | 0 | 0 | 0 | 0 | 18 | 18 |
| [Scripts](classes/Scripts.md) | 12 | 0 | 0 | 0 | 0 | 12 | 6 |
| [Storages](classes/Storages.md) | 13 | 0 | 0 | 0 | 0 | 13 | 1 |
| [System](classes/System.md) | 50 | 0 | 0 | 0 | 0 | 50 | 12 |
| [Timer](classes/Timer.md) | 6 | 0 | 0 | 0 | 0 | 6 | 0 |
| [VideoOverlay](classes/VideoOverlay.md) | 70 | 0 | 0 | 0 | 0 | 70 | 4 |
| [WaveFlags](classes/WaveFlags.md) | 4 | 0 | 0 | 0 | 0 | 4 | 4 |
| [WaveSoundBuffer](classes/WaveSoundBuffer.md) | 33 | 0 | 0 | 0 | 0 | 33 | 4 |
| [Window](classes/Window.md) | 90 | 0 | 0 | 0 | 1 | 89 | 22 |

## 怎么改变一个成员的状态

1. 在 `overrides/<类名>.md` 里加一个小节，标题是 `## <成员名>`。
2. 正文第一行写 `状态：已实现`、`部分实现`、`未实现` 或 `已验证`。
3. 写明证据：测试路径、实测命令和输出，或源码位置。
4. 重跑 `python tools/gen-api-docs.py`。

不要直接改 `classes/` 下的文件，下次生成时会被覆盖。
