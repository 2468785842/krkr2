# 宿主资源、语言与消息

## 本地资源读取

`cpp/core/host/resources/LocalAssetReader.*` 是只依赖 C++17 的本地资源读取器。
它按构造时给定的资源根顺序查找相对文件名；绝对文件名直接访问本地文件，不追加资源根。
不把工作目录隐式加入查找路径，目录不算文件。二进制和空文件均可读取。
文件在调用同步字节回调前关闭；回调返回后字节失效，回调抛出的异常正常向上传递。

`ScopedReader` 在宿主线程安装、恢复读取器。其他线程取得的 shared_ptr 保持读取器存活，
每次查询使用一个完整的读取器快照。
Linux SDL3 入口在 CLI 解析完成后、XP3 校验前，通过 `host/LocalHostServices.*`
安装本地资源和可写目录。资源根为 `/proc/self/exe` 指向的实际程序所在目录下的
`Resources`。作用域覆盖归档校验、脚本启动、主循环和引擎清理。

`TVPHostFileExists` / `TVPReadPackagedAsset` 定义在通用模块的 `resources/HostAssets.cpp`。
未初始化提供器属于宿主接线错误，入口抛出 logic_error，不返回伪造的空资源。

## 语言资源与嵌入消息

`assets/locale/<语言>.json` 的字符串字典由 `locale/LocaleFormat.*` 解析，优先使用
`--user-language`（或别名 `--language`），其次系统语言；缺文件时只尝试一次英文，
缺少文本返回键名。语言字典不是用户偏好配置，也不会被运行时写回。

引擎消息 key/symbol 清单在 `cpp/core/message/script/catalog.json`，英文原文在
`cpp/core/message/script/locales/en_us.json`，其他语言放在同一目录；构建期由
`create_messages.py` 生成嵌入二进制的 `TVPMessages.i18n.inc`，运行时不读取语言文件。
key 使用 `<audience>.<domain>.<subject>` 小写点号格式，`err.*` 和 `ui.*` 要求翻译，
`log.*` 保持英文。`assets/locale/` 是遗留 UI 字典，不再作为引擎消息来源。
`--language` 与 `--user-language` 都影响本进程语言；找不到语言表时回退 `en_us`。

## 可写目录

`host/WritableStorage.*` 只提供存档和运行期数据所需的可写目录，不读写偏好 JSON。
驱动层用 `WritableStorage` 接口在宿主线程安装/恢复提供器；其他线程通过
`RequireWritableStorage()` 获取完整快照。未安装提供器时抛出 logic_error。

Linux 目录为 `$XDG_CONFIG_HOME/<实际可执行文件名>/`，未设置 XDG 时使用
`$HOME/.config/<实际可执行文件名>/`。显式为空的 XDG 沿用旧规则；两个环境变量均缺失时报错。
本地存储使用 UTF-8 文件名。桌面入口在 CLI/XP3 目标校验之前安装资源与可写目录服务。

## 已删除的偏好配置

`GlobalPreference.json`、`Kirikiroid2Preference.json`、`--set`、`arguments`、`keyMap`
以及全部 `ogl_*` / `GL_*` 设置已删除。旧文件如果留在磁盘上不会被读取、迁移或改写。
渲染设置只来自命令行一级参数与内建默认值。

## 独立验证

```sh
cmake -S . -B out/config-tests -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DKRKR2_BUILD_APP=OFF -DBUILD_TOOLS=OFF -DENABLE_TESTS=ON \
  -DKRKR2_TEST_SCOPE=config
cmake --build out/config-tests --parallel 4
ctest --test-dir out/config-tests --output-on-failure --no-tests=error
```

该范围覆盖语言 JSON、资源读取、可写目录和宿主服务安装/恢复，不配置 TJS、窗口、图像或媒体模块。
引擎消息表测试位于 `core/msg`，随 `full` scope 运行。
