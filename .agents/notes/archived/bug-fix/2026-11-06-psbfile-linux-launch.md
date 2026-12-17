# PSBFile 补全与 Linux 宿主上的游戏启动崩溃

Status: archived（已落地修复作为历史证据保留；完整兼容验收不再作为活动任务）

> 2026-12-17 归档：本 note 移入 `archived/bug-fix/`，不再作为活动任务或当前实现与操作依据。
> 正文的已修项、验证结果与未验收边界仍保留为历史证据；归档不代表完整游戏兼容已验收。

## 问题

PSB 解析器已有实现，但 `load(Octet)` 为空分支、文件加载引用未初始化的 `PSBMedia*`；
在 Android 的 DroidDeck Linux 会话里跑真实游戏时，启动与交互链路连续暴露多处崩溃与语义缺口。
调试使用用户授权的独立副本，游戏资源、存档与插件不进入仓库。

## 已修（现象 / 根因 / 修复）

| 现象 | 根因 | 修复 |
|---|---|---|
| 空字符串长度与索引异常 | `GetLength` 的 null-this 在优化下被删除 | 显式判空，并把 `-fno-delete-null-pointer-checks` 作为 tjs2 的 PUBLIC 选项传给内联消费者 |
| 创建存档目录/删除文件路径异常 | 返回值取反、fstat 删除不存在文件后仍转本地路径 | 修正返回值语义，合成 XP3 回归覆盖创建、二进制保存/读回与重复删除 |
| 打开含 PSB 场景即崩溃（PC `0x123a518`） | 资源注册走未初始化的局部 `PSBMedia*` | 统一到共享 `PSBMediaRegistry`，副本可加载 `ezsave.PIMG`、`bgmtitle.PIMG` |
| 显示路径第二处崩溃（PC `0x12b64a4`，`memGetTablesImpl`） | `blFontFaceCreateFromData` 用 raw 指针后立即 `delete[]` 字体数据 | 改用 BLArray 重载持有数据，两个字体入口共用 RAII helper |
| 标题空画面 | 现有解析器总转义左方括号，`[emb escape=false]` 变文字 | 给既有展开路径加开关，默认保留转义；合成测试覆盖 false/&false/true/省略 |
| 桌面 Enter 无回调 | `CCKeyCodeConv.cpp` 把 `KEY_ENTER` 放在 `return 0` 分支 | 合并到 `VK_RETURN`，增加 opt-in X11 真按键 CTest |
| 标题按钮无焦点、方向键无效 | ButtonLayer 默认关 focusable，且游戏顺序与画面顺序相反 | 默认关闭的 `-controllerfocus=yes`：按实时位置在可见可用标准 ButtonLayer 间导航，过滤裁剪/父级/焦点链/模态范围 |
| Enter 进入回调但不激活 | 官方 ButtonLayer 的鼠标 onExecute 与键盘 click 分离 | 导航模式下用原命中测试走 mouse down/click/up，取消重复键盘分发 |
| `Member "clipAlphaRect" does not exist` | `layerExBTOA` 未提供该原生方法 | 补原生实现与合成像素测试；不修改游戏脚本或存档 |

## 结果与证据入口

- ARM64 Release CI 逐轮通过；最终源码 `72932a4` 实际注册并通过
  `psbfile-runtime`、`layer-alpha-runtime`、`x11-keyboard-runtime`、`x11-controller-focus-runtime` 4/4，
  外加普通 TJS/XP3/存档回归。发行包 SHA256 `be17fbc635f1671eb60651ef3f405f5ed3fd83dcea7c4ac42e7fe26088c29c32`，
  引擎 SHA256 `f6a030e40f0adc8db688d53df83f1d4d6f85fe0da826fc1028880a7f05e7350e`。
- 手机实机：标题菜单正常显示；三次 Down 依次选中 start/load/option，A 打开设置、B 返回标题；
  游戏越过 `start.ks:23`，推进到双角色与街道场景，`layerExBtoA.dll` 加载成功。
- 像素测试的已知陷阱：已有 OpenGL `getMainPixel` 按 BGR 读回（`0x123456` → `0x563412`），
  旧发行引擎同样复现，因此改为比较裁剪前 RGB 并按 RGB×255/256 推导半透明期望。

## 仍存在的问题

- 实际游戏最后由外层强停，**正常退出未验收**；完整剧情、音视频与存读档未验证。
- 实体手柄、多游戏样本与厂商 IME 未验收；Xvfb/softpipe 的启动与像素不能替代 DroidDeck 的真实 GPU 路径。
- 只补全 PSB v1–v3 路径：LZ4/解密路径无本次回归覆盖，不声明闭源插件完全兼容或 v4 支持。

## 完成条件

游戏能从标题进入剧情并经游戏自身确认框正常退出，存读档与音视频各有独立证据；
本页的崩溃与语义修复不构成完整游戏兼容结论，note 保持 proposed。
