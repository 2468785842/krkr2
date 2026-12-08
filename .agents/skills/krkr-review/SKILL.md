---
name: krkr-review
description: 对本地尚未推送到远端的改动做代码 review 与 clang-format 20 格式化：按项目契约逐项核对 diff、检查测试登记与隐私项、只格式化改动文件；提交前自检、review 他人改动或整理待推送提交时使用。
---

# KrKr2 代码 review 与格式化

**范围**：只看本地还没推到远端的改动——工作区（含未跟踪文件）加领先 upstream 的提交。
已推送的历史不属于本次 review 对象，也不整仓格式化。

## 0. 定基线

```sh
git status --short                                      # 保留已有改动；?? 是新文件，git diff 看不到
git rev-parse --abbrev-ref --symbolic-full-name @{u}    # 当前为 origin/dev
git log --oneline @{u}..HEAD                            # 待推送提交
git diff @{u} --stat                                    # 已提交未推送 + 工作区
git diff @{u} -- <file>
```

没有 upstream 时显式用 `origin/dev` 作基线。逐文件先读所属模块的接口、调用方、实现与测试；
契约以 [AGENTS.md](../../../AGENTS.md) 的「修改前先读」和对应 docs 专页为准，不按记忆判断。

## 1. 核对项

| 改动面 | 必须确认 |
|---|---|
| TJS/字节码/绑定 | dispatch flags、objthis、错误码、AddRef/Release 配对 |
| 脚本加载 | 源码/表达式/字节码三路、文件名行号、上下文与异常 |
| 文件/归档 | 路径规范化、查找顺序、流所有权 |
| 窗口/输入 | 坐标、DPI、IME、事件顺序、销毁期回调 |
| 图像/渲染 | pitch、裁剪、alpha、混合/插值、纹理寿命、读回 |
| 视频/音频 | 时间基、线程、暂停恢复、设备与资源释放 |
| 插件 | 导出接口、原生实例身份 |
| 构建/依赖 | 目标依赖与配置期依赖分开，PRIVATE 不保证静态库隔离 |
| 测试 | 新用例登记到 `tests/unit-tests/**/CMakeLists.txt` 的 `krkr2_add_catch2_tests`；只放文件不会注册 |

固定要单独指出的三类：

- **越界**：顺手重构、无关重命名、整仓格式化、删注释都不算修复。
- **捷径**：不回退到 Cocos/OpenCV 等旧后端；不用空实现、删失败测试或放宽断言代替修复；
  换后端或改渲染必须先有同机基线。
- **插桩**：`KRKR2_ZONE` 不得改变渲染结果，同场景帧哈希必须不变。
- **隐私**：跑 [AGENTS.md](../../../AGENTS.md) 的提交前 grep 自查，逐条确认没有真实用户名
  （该命令自身那一行也会被命中，属正常）；游戏名、安装目录、会话标识用 `<GAME_ROOT>` 一类占位符。

findings 分三级：**阻断**（契约、行为或兼容性退化）、**应修**（规范、证据缺失、越界）、
**建议**（可读性）。默认只读不改代码；用户要求就地修时才动手，并单列改过的文件。

## 2. 格式化

CI 的 `format-check` 用 clang-format 20 扫 `cpp/` 和 `platforms/`（cpp,cc,h,hpp,inc），
本机版本也必须是 20.x（`clang-format --version`）。只格式化本次范围内的文件：

```sh
git clang-format @{u}          # 直接改
git clang-format --diff @{u}   # 先看
```

没有 `git-clang-format` 时（pip 的 `clang-format==20.1.8` 会一起装）退回逐文件，
未跟踪的新文件 `git diff` 列不出来，要一起传进去：

```sh
git diff --name-only @{u} -- 'cpp/**' 'platforms/**' | xargs clang-format -i
clang-format --dry-run --Werror <file>   # 只检查
```

- `.clang-format` 是 `SortIncludes: Never`：include 顺序是手写的，格式化不该重排；
- 提交前对比格式前后的 diff，确认只动了缩进与换行，没有夹带逻辑改动；
- CMake、JSON、Markdown、Python 在仓库里没有格式化器，不自造规则，也不用外部工具重排；
- `.clang-tidy` 只作本地参考（CI 不跑），不当门禁，也不新增配置外的检查。

## 3. 交付

报范围（待推送提交 + 文件清单，含未跟踪文件）、findings 与分级、实际执行的命令与结果。
「编译通过 ≠ 游戏兼容，零测试 ≠ 测试通过」：没跑的构建、平台与范围明确写没跑。
