# Sabbat 人物渲染差异：逐轮记录

本文件是 [2026-12-05-sabbat-character-frame-diff.md](2026-12-05-sabbat-character-frame-diff.md)
的逐轮过程记录，默认不加载；结论以主 note 为准。全部数字来自脚本，无人工读图。

## 2026-12-05 19:41 的原始现象与当时的错误定性

驱动到 `start.ks` 后记录 41 帧，层树 0..6 层无任何立绘层，40 帧只有 1 条 `load graphic`
（`title_main/pixel.png`），背景 `空_青空` 正常（`B_20.bmp` mean≈(126,156,198)、约 10 万唯一色）。
当时据此把问题定性为引擎立绘缺陷，并写了「先排除 ①②③④，最后才查选图表」的嫌疑排序。

事后看，这个样例本身不成立：41 帧里 36 帧停在 `start.ks:43`、`sceneStorage` 为空、
层树里没有 `立ち絵画像プール用`/`PSD情報プール用`。立绘尚未被创建。

## 定位场景：conductor 与 player 是两套状态

`text()` 走的是 `kag.conductor.curStorage/curLine`（`cpp/core/environ/headless/HeadlessState.cpp:166-179`），
恒为 `start.ks:43`——外层 `[sceneplay]` 那一行。剧情由 `world_object.player` 推进：

| 表达式 | 实测 |
|---|---|
| `world_object.player.scenario.lines.count` | 2163，与 `out/psb-dump/scn001/*.json` 的 `*chapter11` 2163 行一致 |
| `world_object.player.getLine(74..83)` | 与 dump 逐条对应（74→`32`，76→`"cg_秀明.stand"`，82→`[38,33,34,null,77,1728]`） |
| `world_object.player.cur` | 场景行号（到首个立绘帧为 82） |
| `world_object.player.curPoint` | 存档点计数（同帧为 37），**不是**行号 |

早期把 `curPoint` 当行号读，导致 `.scn` 行号对不上，浪费过一轮。

## 期望模型与三个误判来源

用 `.scn` 的 `character` 声明沿行号折叠得到「该行应当在场」的角色集合。`showmode` 语义在
`system/KAGEnvImage.tjs:1347` 核过：`(prevShow?2:0)+(isShow()?1:0)`，即 0=一直隐藏、
1=新显示、2=新隐藏、3=保持显示。

按这个模型跑 700–900 帧长扫，只出现过一个候选失败帧 `*chapter11:387`，随后被证伪：

| 步骤 | 结果 |
|---|---|
| 逐帧扫描 382–400 行 | `n=31` 进入 387；`n=37` `秀明` 以 `trans_秀明` 出现在 `裏-背景`；`n=42` 换页到 `表-背景` |
| 原因 | 该行与 `mosaic` / 750 ms 转场同时声明 `秀明`（`showmode:1`），采样落在声明帧，对白页还未建好 |
| settle 复检 | 再走 1 帧即收敛 |

因此判定时必须：排除 `立ち絵画像プール用`/`PSD情報プール用` 缓存层、把 `trans_<角色>` 算作
在场、从期望模型里剔除 `class:"character"` 但无立绘素材的 `ch_effect`。

## 立绘真的在画：受控 A/B

同一帧把 `秀明` 层 `visible=false` 再截图：

| 场景 | 变化 | bbox | max delta |
|---|---|---|---|
| `*chapter11:78` | 189,926 px = 20.61%（复跑 193,830 / 21.03%） | `x[437,1118] y[0,719]` | 229 |
| 存档恢复后 | 17.1% | `x[436,812] y[0,614]` | 224 |

bbox 填充率 0.387、逐行宽度 195→356→196→278 起伏，是字符轮廓而非矩形。

## 存档续玩：CONTINUE 是禁用态

标题 `continue` 层实测 `opacity=128`（禁用），点它不加载。改用
`kag.loadBookMark(0)`（`system/MainWindow.tjs:4983`），返回 1。
`kag.saveBookMark(0)` 落盘为 `savedata/data_quick_01.bmp`——`saveThumbnail` 开启时书名文件名
带 `.bmp` 后缀，早期按 `.ksd` 找文件找错了。

恢复后层树与存档时点一致，`秀明` 依旧 `visible=true opacity=255`；恢复瞬间层名是
`trans_秀明` 且在 `裏-背景`，等 `trans_*` 全部消失后再判才准（早期在转场中途读
`kag.fore.base.children` 找不到 `秀明`，hide 空转，误以为是失败帧）。

## 固定顺序归因（对应主 note 第一节）

| 步 | 检查 | 数值结论 |
|---|---|---|
| ① | 层是否存在/可见/在画 | `:78` `秀明` `0,0 1280x960` `vis=true` `op=231` `hasImage=true` `order=4`；A/B 20.61% |
| ② | TLG 解码 | fgimage 1556 个 .tlg 全 TLG5/4ch、1551 非 POT、0 个 TLG6；独立解码 `秀明a_1017/1876/1785` 得 alpha 33.5%/13.4%/58.4%，尺寸与池层一致 |
| ③ | 合成 | 本构建唯一渲染器为 software（`cpp/core/environ/launch/LaunchOptions.cpp:155-158`），无 POT/GL 变量；A/B 轮廓证明混合生效 |
| ④ | 资源解析 | `main/Storages.tjs:38-49` 注册 `fgimage/<角色>/`；裸名 `秀明a_1017` 落到 `fgimage/８－秀明/` |
| ⑤ | 选图与偏移 | 未出现缺部件或整身偏移，未动 |

## 原版侧：为什么配不上

| 尝试 | 结果 |
|---|---|
| `--gdi` + 真实鼠标点 (200,598)，每 2 s，110 s | 90 帧里只有 9 个不同画面 |
| 存档继续同法 | 77 帧里 14 个不同画面 |
| 键盘 Enter 每 1.5 s | 44 帧里 5 个不同画面，24 s 后完全冻结 |
| Frida `probe_eval.js --eval "kag.loadBookMark(0)"` | `Error: system error`，`TVPMainWindow.visible=false` |
| `--gdi` 点 CONTINUE (60,591) | 18.9 s 起画面逐字节相同 |

现有 11 张 oracle 帧彼此在 15–20 s 内差异 ≤1.6%，与引擎任一已覆盖帧（含零售续玩 24 帧
line 163）的最小掩码差异 95.22%，320×180 灰度梯度相关 −0.005…0.023。即没有共同边缘结构，
不是颜色/抗锯齿差异。

采集口径也变了：oracle 报告记录的桌面 2560x1606，本会话桌面 1536x864，本轮原版窗口
1296x778 而 oracle 帧是 1280x720。

## 曾踩到的工具行为

- `eval` 只接受**单个表达式**，多语句脚本直接 `Syntax error`；循环/条件要靠多次 eval 拼。
- 场景播放器初始化前读 `world_object.player.curLabel` 会抛
  `Cannot convert the variable type (() to Object)`，探针要包 try。
- `world_object.env.objects` 只含 `bgm`。立绘不走 env 对象字典，反查素材要用
  `load graphic` 增量 + `.stand` 描述符：`秀明.stand` 内容为 `filename:'秀明a'`，
  对应 `fgimage/８－秀明/秀明a_1017.tlg`。
- 引擎侧推进对白用 (640,620) 有效；原版侧只有消息窗 (200,598) 有效。两侧不能混用坐标。

## 窗口模式：定位「立绘不渲染」的过程

先用 headless 跑通一切、却在用户的窗口运行里复现不出来，差别在 `--rpc=stdio` 会强制 headless
（`cpp/core/environ/LaunchOptions.cpp:98-100`），所以此前所有验证都没窗口。

按用户方式起窗口后日志一直刷 `Rebuilding Auto Path Table`，`found` 从 49299 涨到 183820、
单次 3.6 s，45 s 过不了启动画面，一张 `load graphic` 都没有。

排查顺序与结果：

| 步骤 | 结果 |
|---|---|
| `-NoNewWindow` 起，以为控制台抢焦点导致失焦清表 | 换正常窗口启动仍循环，说明不止焦点问题 |
| 查 `AutoPathTableInit` 守卫 | `:863` 有守卫、`:955` 置位，说明有人复位 |
| 查到 `OnCompact(DEACTIVATE)` 的 `TVPClearAutoPathCache` | `:768-775`，`Application.cpp:786-805` 派发 |
| 加 `TVPAddLog` 探针到 `TVPAddAutoPath` | **死锁**：`TVPAddLog` 会重入 `TVPCreateStreamCS`，进程只打 5 行就卡住 |
| 改为不做探针，直接给递归扫描加缓存 | 单次重建 3590 ms → 511 ms，窗口起来并进标题 |

探针死锁这条要记住：`TVPAddAutoPath` / `TVPRebuildAutoPathTable` 都在
`TVPCreateStreamCS` 临界区内，不能在里面调 `TVPAddLog`。

修好后窗口模式流程：ATTENTION → 标题（五角色 E-mote）→ START → 正片；推进到 `*chapter11`
后日志出现 `秀明a_1017/1876/1785` 与 `_0_` 差分图，立绘渲染正常。`ctest` 201/201 通过。

判读纠正：走廊那张图里的人（走开男生、右侧看书男生、背景女生）属于背景图
`学院_廊下モブa.png`，不是立绘；用户指出这一点后重新定位到真正的立绘帧。

素材命名也核过：`patch/` 下 `.tlg.bin` / `.ks.scn.psb` / `.txt` 是解包器留的副本，魔数分别
是合法 TLG5 / PSB / TLV 字体，对应的无后缀正本树里都有，改名不需要。
