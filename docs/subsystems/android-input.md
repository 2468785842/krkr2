# Android 提交文本与按键桥

当前 [Android SDL3 宿主](android-sdl3.md) 使用 SDL Android Java 层。Gradle 将
IME 与物理键盘的文本提交接到 `KrkrTextInput`，经共享 UTF-16 编码器转换为标准
UTF-8，再由 SDL 投递文本事件。按键、触点和 IME 生命周期仍经 SDL 处理。

## 旧 Cocos 输入桥

以下内容记录 Git 基线 `c494ea0` 中的输入实现、测试工程与 APK 验证。

### 历史输入链路

`DummyEdit` 的硬件监听与 IME 的 `SDLInputConnection.sendKeyEvent` 共用 `handleKeyEvent`。
类名为历史命名，不依赖 SDL 后端。打印键由 `getUnicodeChar()` 得到完整码点，
按下时经 `Character.toChars` 提交一次，抬起不再提交；空格、ACTION_MULTIPLE 字符串走同一入口。
Ctrl/Meta 快捷键不当作字母提交；AltGr 的 Ctrl+Alt 组合仍允许字符查询。
死键先保存重音，再与后续字符组合；重复重音可提交重音字符，退格可取消尚未提交的重音。

IME `commitText` 只通知一次原生 sink，并保留 BaseInputConnection 的 editable/组合区域维护。
`setComposingText` 只更新 Android 的预编辑缓冲，最终 commit 才进入引擎；本桥不实现候选窗。
普通退格、deleteSurroundingText(1,0) 和 deleteSurroundingTextInCodePoints(1,0)
均走原生 DEL 的按下/抬起；后者按码点维护 Android 缓冲中的代理项。
其他范围删除仍由 BaseInputConnection 处理，没有新增任意游戏文本范围编辑协议。

`KR2Activity.nativeCommitText` 与 `nativeInsertText` 使用同一个
`platforms/android/cpp/AndroidTextInput.h::readCommittedText`：
读取 jstring 的显式 UTF-16 长度，以 RAII 释放 GetStringChars，再调用
`core_input::encodeTextInput` 得到标准 UTF-8。完整复制的字节串经既有 Android 事件队列进入引擎线程，
不保留 JNIEnv、jstring 或 JVM 字符指针到回调中；提交与原生键事件使用同一队列。

不能将 GetStringUTFChars 返回的 Modified UTF-8 交给严格 UTF-8 解码器。
补充平面字符必须编码成四字节 UTF-8；NUL 保留在显式长度内；未配对的代理项整段拒绝。
空串是有效转换，桥不为其排队；null 或转换失败同样不提交。
引擎端仍逐 UTF-16 单元产生 `onKeyPress`，零单元沿用窗口适配器的过滤规则。
原来把 Android KEYCODE 发送到 `onCharInput` 的额外接口已移除。
`newCursorPosition` 保留原 Java 接口，原生端仍未新增按此参数调整游戏光标的能力。

## 验证

共享编码器的 8 项编解码用例随 platform 范围运行；full 范围另与真实 Cocos 转换结果对照所有合法标量。
独立 Android 测试工程在 `tests/android-input/`，实际编译生产 SDLInputConnection、core_input 与 JNI 读取器，
使用 Android Framework 和 ART，不使用 Android 方法空实现或 JVM 桩替代。

准备 JDK 17、Android SDK 34、NDK 28.0.13004108、CMake 3.31.1 和已启动的 x86_64 模拟器后，
从仓库根目录执行：

```sh
bash platforms/android/gradlew -p platforms/android --no-daemon :app:compileDebugJavaWithJavac
bash platforms/android/gradlew -p tests/android-input --no-daemon connectedDebugAndroidTest
```

该工程历史上由 `android-input-tests.yml` 运行；该工作流已随 Android/Apple 构建暂停一并删除，
当前没有 CI 作业执行它，需按上面的 gradle 命令手动运行并在实际 XML 报告中核对发现项，
拒绝缺失报告、零测试、失败或跳过。
覆盖一次提交、Unicode、NUL、预编辑到提交、键码与文本分工、普通/码点退格、死键及 JNI 存储生命周期。

这是独立测试 APK 的输入桥契约；Java 全量编译不等于生产游戏 APK 的 NDK 链接通过。
它没有运行 Cocos/TJS 游戏、物理键盘、真实厂商输入法、ARM64 或移动 surface 生命周期。
游戏内最终回调、退出和焦点恢复仍需自制 TJS 场景及完整 APK 独立验收。

## 完整运行时 APK 构建

完整 Cocos/TJS 运行器使用原 `platforms/android` 工程。默认仍构建 arm64-v8a 和 x86_64；
可按 ABI 分开验证，减少单轮交叉编译范围：

```sh
bash platforms/android/gradlew -p platforms/android --no-daemon -Pkrkr2.androidAbis=x86_64 :app:assembleDebug
# ARM64 改为 -Pkrkr2.androidAbis=arm64-v8a；逗号分隔可同时指定两个 ABI。
gh workflow run ci.yml --ref dev -f platform=android
```

ABI 由拆包规则统一选择，不与 ndk.abiFilters 重复配置。单 ABI 不额外生成通用 APK；
默认双 ABI 保留两份拆包和通用 APK。Android 本身不构建桌面 Catch2/命令行工具，
CMake 显式关闭对应开关；PSD 和其余默认运行时功能保持开启。

该模式由 `build-android.yml` 的 `android` job 执行（由 `ci.yml` 的 `format-check` → `android` 调用，也可按上面的命令手动运行），
先配置完整原生依赖，再按 ABI 矩阵组装 Debug APK。
使用既有 SDK、NDK 28 和 vcpkg 基线，以文件缓存保存已完成的依赖，不要求 NuGet 或临时发布签名。
每轮缓存另存运行身份，以免一次失败保存的空缓存永久挡住后续更新。
原有 Release 构建入口保持独立；此模式产出的是 Debug 验证包。

`scripts/check_android_runtime_apk.py` 核对 APK 必需资源、JNI 导出、单 ABI 与 ELF 依赖；
逐个检查 ELF 架构与 DT_NEEDED，要求依赖来自 APK 或 Android API 28 系统库。
APK、日志、CMakeCache、编译清单、安装闭包与 build-manifest.json 随 `krkr2-android-<abi>` artifact 保存。
构建、链接和打包通过仍不代表游戏内 TJS 回调或设备兼容通过；
两种 ABI 的成功产物、构建身份及限制见[完整运行时验证记录](../../.agents/notes/implemented/testing/2026-11-05-android-runtime-build.md)。
