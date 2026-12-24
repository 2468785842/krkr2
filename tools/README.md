# 仓库工具

每个工具都按"基准来源"归类；原 `game-smoke` 回归套件已移至 [`tests/smoke/`](../tests/smoke/README.md)，
工具脚本继续共用其 `core/` 里的 helper。
头部四行含义：**Role** 做什么，**Lifecycle** 何时该删/何时维护，**Platform** 在哪能跑，**Needs** 需要什么。

## 总表

| 工具 | Role | Lifecycle | Platform | Needs |
|---|---|---|---|---|
| [migration](migration/README.md) | 新旧脚本后端对照（TJS2 ↔ Ciallang） | 临时，随 `cpp/core/tjs2/` 删除 | 桌面 | 含 Ciallang 后端的一个构建 + 隔离副本 |
| [psbfile](psbfile/README.md) | PSB 合成夹具生成与 TJS 接口冒烟 | 长期 | 需显示服务的桌面 | `krkr2`（内建 `psbfile`/`layerExDraw`）；`--generate` 只需 Python 3.11+ |
| [reference-exe](reference-exe/README.md) | 用原版 exe 观察真实行为，给自制运行时对照 | 长期（每次对照任务复用） | 仅 Windows | Frida + Python；调试器与 Ghidra 按需，见 `doctor.py` |
| [trace](trace/README.md) | 观测与对拍：无头协议探针、确定性、双引擎帧与执行轨迹比较 | 长期 | 桌面三平台 | `krkr2`；`headless_diff`/`headless_compare` 双引擎对拍需两个脚本后端构建 |
| [xp3](xp3/README.md) | XP3 归档检查与解包 | 长期 | 全平台 | CMake/Ninja 或现成二进制 |
| [fetch-docs.py](fetch-docs.py) | 把 skills/ 引用的第三方文档与源码下载到 `.docs-cache/`（不进 git） | 长期，随 `skills/` 的资料清单维护 | 全平台 | Python 3.11+、git、网络 |
| [gen-api-docs.py](gen-api-docs.py) | 扫描引擎原生类注册代码，生成 [engine-api](../.agents/skills/engine-api/SKILL.md) 的类参考（`classes/`、`index.md`、`status.md`） | 长期；原生绑定变化后重跑，CI 用 `--check` 检查是否过期 | 全平台 | Python 3.11+；签名需要先运行 `fetch-docs.py` |
| [generate_version.py](generate_version.py) | 从根 `vcpkg.json` 的唯一产品版本生成 `version.json`、`Version.cmake`、`Version.hpp`、`krkr2/Version.hpp` | 已实现；版本契约或渠道规则变化时维护，生成物不提交 | 全平台 | Python 3.11+ |
| [release_assets.py](release_assets.py) | 整理发布产物与元数据，供手动发布工作流调用 | 已实现；随 `.github/workflows/release.yml` 同步维护 | Python 3（GitHub Actions `ubuntu-24.04`） | 已有发布产物与 workflow 参数；不负责编译、测试或保存 secret |

对自身黄金输出的回归（原 `game-smoke`）现位于 [`tests/smoke/`](../tests/smoke/README.md)：
生成脚本、真实游戏副本与原生窗口探针随该目录维护，入口与数据约定见 `tests/smoke/README.md`。

## 版本生成（generate_version.py）

已实现；根 `vcpkg.json` 的 `version-string` 是唯一产品版本来源。

```sh
python tools/generate_version.py --output-dir DIR
```

`--output-dir` 指定生成目录；可选 `--manifest FILE` 覆盖默认的根 `vcpkg.json`。工具在 `DIR` 下生成 `version.json`、`Version.cmake`、`Version.hpp` 与 `krkr2/Version.hpp`；内容未变时不重写，生成物留在构建目录、不提交 Git。

版本串为 `major.minor.patch` 加可选 `-<prerelease>`，数字标识不允许前导零。`version.json` 的四个契约字段：

| 字段 | 契约 |
|---|---|
| `version` | `vcpkg.json` 的完整 `version-string`（如 `2.0.0-preview.1`） |
| `version_code` | 由版本推导的单调递增整数，用于 Android `versionCode` 与更新比较；同一基线正式版大于预发布版，预发布序号递增 |
| `channel` | 由预发布后缀推导：无后缀为 `stable`，`preview.N` 为 `preview`，`rc.N` 为 `rc`；未知后缀校验失败 |
| `tag` | 发布标签，严格等于 `v<version>`（如 `v2.0.0-preview.1`） |

`Version.cmake` 供 CMake 读取，`Version.hpp` 供 C++ Core 使用；Android Gradle 与 Rust Launcher 读取 `version.json`。编译环境信息不由该脚本生成，由 CMake 生成本地 `BuildInfo.hpp`，隐私约束见[产品版本与构建信息](../docs/guides/building.md#产品版本与构建信息)。生成内容只含版本与渠道等公开信息，不包含本机路径、用户名或环境变量。

## 控制台输出与中文

脚本入口统一调用 `tests/smoke/core/console_io.py` 的 `ensure_utf8_console()`：它把
stdout/stderr 重配为 UTF-8 + `errors="replace"`，否则 Windows 的 cp1252 控制台上
`print("通过：…")` 会抛 `UnicodeEncodeError`（ctest 直接跑这些脚本，崩溃点会落在成功消息里）。
只改编码、不改内容：中文诊断信息保留。**例外**：stdout 被当作数据解析的脚本（如
`pixel_diff.py`）输出保持纯 ASCII，重配编码不改变这些 ASCII 字节，格式断言不受影响。
新增入口脚本若会打印非 ASCII，请一并接上该 helper；`tests/python/smoke/test_console_io.py`
会静态检查这条（范围：`tests/smoke/`、`tools/trace/` 与 `tools/` 顶层的入口脚本）。

## 归类依据

| 基准来源 | 目录 | 判定 |
|---|---|---|
| 新旧后端对比 | `migration/` | 结论依赖两个后端同时存在，故设删除条件 |
| 原版 exe 对照 | `reference-exe/` | 需要商业 exe 与主机级输入注入，不进 CI，只用游戏副本 |
| 自身黄金输出回归 | `psbfile/` | 不依赖外部实现，可用生成脚本复现；原 `game-smoke` 已移至 [`tests/smoke/`](../tests/smoke/README.md) |
| 外部资料缓存 | `fetch-docs.py` | 只下载到忽略的 `.docs-cache/`，不改写内容，不进 CI |

跨类工具（如一致性测试集）先登记在 `.agents/notes/proposed/` 再决定归属，不直接塞进某个目录。

## 发布资产整理（release_assets.py）

- **Role**: 整理发布产物与元数据；在 `.github/workflows/release.yml` 中用于 `validate`、`asset-name`、`android-symbols`、`encrypt-dir` 与 `collect` 等步骤；当前发布链只收集 Android（arm64-v8a、x86_64）公开产物与对应加密符号。
- **Lifecycle**: 已实现；随 `.github/workflows/release.yml` 的资产命名、符号包处理和发布校验同步维护。
- **Platform**: Python 3（在 GitHub Actions `ubuntu-24.04` runner 上运行）。
- **Needs**: 工作流传入的 `--version-json`、`--directory`、`--output-dir`、`--publish`、`--confirm-tag` 等参数及已有发布产物；不负责编译、测试或保存 secret。

工作流仅支持手动 `workflow_dispatch`。`publish: true` 还要求 `confirm_tag` 与生成 tag 一致、Android 签名 secrets 齐全、仓库为 workflow 指定的 canonical repository，且同名 tag/Release 尚未存在；`publish: false` 可做不发布的 dry-run。完整输入、secrets、权限与注意事项见 [`docs/guides/building.md`](../docs/guides/building.md#发布工作流仅手动)。

`collect` 生成 `release-notes.md` 时优先使用 `.github/release-notes/<version>.md` 作为主文案，再追加提交、下载、SHA-256、私有符号与反馈说明；没有对应文件时使用通用说明。
