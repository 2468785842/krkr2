# Sabbat of the Witch 人物渲染差异：对拍方案与已证伪的前提

Status: implemented

> 2026-12-17 结项：motionplayer / 游戏兼容专题移入 `implemented/game-compat/`，不再作为活动任务；
> 正文保留的未验证范围与后续线索仍有效，作为能力边界。

> 历史命令：`--renderer` 与软件渲染后端已于 2026-12-15 删除，下文含 `--renderer=software` 的命令
> 仅作历史复现记录；当前实现见[纹理呈现 · 架构决定](../../../../docs/subsystems/render-presentation.md#架构决定gpu-唯一渲染后端)。

## 问题

以 `<GAME_ROOT>` 的原版 exe 为 oracle，对拍引擎的隔离副本，定位并修复**人物
（立绘）**差异：没人物、整身位置/大小不对、部件缺失/错位。字符与文字抗锯齿不参与判定。

本页原先据「引擎层树 0..6 层没有任何立绘层、40 帧只 1 条 `load graphic`」把问题定性为引擎
立绘缺陷。**这个前提已被证伪**，原版侧采集能力与本轮证据都不支持「引擎人物渲染有缺陷」。
下文按「已证实的现状 / 仍未覆盖 / 下一步」重写，不再保留旧的通过式判定。

## 一、已证伪：原来的「无立绘层」是驱动没推进对白

那次失败样例（41 帧）里 36 帧停在 `start.ks:43`（外层 `[sceneplay]` 行），全程
`sceneStorage` 为空，层树里既没有 `立ち絵画像プール用`/`PSD情報プール用`，也没有任何角色名
层，`load graphic` 总计 1 条。根因是驱动脚本点完 Start 后**没有继续点击推进对白**，停在
`001.共通－オナニーマスター.ks` 第 78 行之前的无人物开场。

推进到 `*chapter11:78` 后立绘正常存在且在画：

- 层 `秀明`：rect `0,0 1280x960`，`visible=true`，`opacity=231`，`hasImage=true`，`order=4`
  （在 `stage` 之上、`表メッセージレイヤ0` 之下）。
- 受控 A/B（同帧把该层 `visible=false`）：变化 **189,926 px = 20.61%**（容差 >8），
  bbox `x[437,1118] y[0,719]`；阶段复跑得 193,830 px / 21.03%。轮廓是字符形而非矩形，
  说明混合链真实生效。
- 存档恢复路径同样正常：`秀明` 变化 17.1%（bbox `x[436,812] y[0,614]`）。

**结论**：可驱动范围内未复现「渲染不出人物」。`cpp/` 中没有可执行的立绘缺陷点；立绘缺省
只发生在剧情行 <78 的帧。

## 二、定位场景的正确方法（原记录写错）

| 错误用法 | 正确用法 |
|---|---|
| `kag.conductor.curStorage` / `curLine` | **恒为 `start.ks:43`**（外层 `[sceneplay]`），不能定位场景 |
| `curPoint` 当行号 | `world_object.player.cur` 才是**场景行号**，索引 `player.scenario.lines`（已与 .scn dump 逐条核对 2163 行）；`curPoint` 是**存档点计数** |

## 三、判定「有立绘」必须处理的三个陷阱

不处理这三条会把每次转场都误判成丢人物：

1. **排除缓存层**：`立ち絵画像プール用` / `PSD情報プール用` 里也有角色名层（如
   `秀明.stand_秀明a`、`秀明a_0.txt_制服`），`visible=false`，不是画出来的立绘。
2. **转场期算在场**：转场时新页在 `裏-背景` 组装、层名被改成 `trans_<角色>`，结束才换页成
   `表-背景` 的 `<角色>`。判定时要去掉 `trans_` 前缀。
3. **排除 `ch_effect`**：`.scn` 里有 `class:"character"` 但无立绘素材的 `ch_effect`
   （画面特效）。按 `.scn` 建模期望时必须剔除。

期望模型可这样做：`.scn` 每条 `character` 声明的 `showmode`
（`(prevShow?2:0)+(isShow()?1:0)`，见 `../../../../games-local/sabbat`）
沿行号折叠。该口径下 `*chapter11` 首个人物行是 78。

## 四、续玩路径（原记录未提）

标题的 CONTINUE 条目在本 build 是 `opacity=128` 的**禁用态**，点它无效。续玩要走
`kag.loadBookMark(0)`（`../../../../games-local/sabbat`）。存 0 号档用
`kag.saveBookMark(0)`，落盘为 `savedata/data_quick_01.bmp`（`saveThumbnail` 开启时书名文件名
带 `.bmp` 后缀，**不是 `.ksd`**）。零售自带存档锚点可让引擎落到 `*chapter11:163`
（`秀明` `opacity=255`），但原版侧仍驱动不到同一行（见第八节）。

## 五、原版抓帧：旧结论「约 46 s 后 D3D 设备失效」的真实根因

原记录把它写成单一「设备失效」，实测是三条独立原因叠加：

1. **工厂槽位猜错**：旧脚本按文档把 `IDirect3D9` 的 16/20 槽当 `CreateDevice`/`CreateDeviceEx`。
   实测这套 d3d9 上真正带 `hFocusWindow` + `D3DPRESENT_PARAMETERS` 的调用在 **16 号槽**，
   旧代码于是在 `args[6]` 读到栈残留值当设备指针。
2. **跨线程并发**：定时器兜底在非渲染线程调 `GetRenderTargetData`，与 Present 线程并发；
   D3D9 非线程安全。现在只在 Present 里抓。
3. **设备重建后用旧指针**：最后成功帧在 `atMs≈46.1 s`（`presentCount=3129`），之后一路
   `access violation accessing 0xffd9001d`。游戏换屏幕模式时 `Release` 旧设备并重建。

**现状**：oracle 帧改由 `--gdi` 窗口像素产出（强制 1280x720 client，原生 1:1，不缩放）。
**D3D 后备缓冲路径仍未通**；`tools/reference-exe/frida/src/m0_frame.ts` 已重写（不再猜槽位、
抓帧只在 Present、Reset/Release/TestCooperativeLevel 全记录），但在这个标题上未命中设备，
文件头已写明。

## 六、会污染现象的工具侧缺陷（必须记着）

- `run.py` 用 frida `get_process` 判活会把活进程判死 → 从不 kill → 残留实例让下次运行只拿到
  `#32770「サノバウィッチはすでに起動しています」` 对话框而没有 `TVPMainWindow`。
- `PrintWindow` 在这台虚拟显示器返回**陈旧表面**（连续 12 次、3 s 间隔逐字节相同）→ 默认改
  桌面 DC BitBlt（`--shot-source screen`）。
- TVP 窗口不在前台时**停止绘制** → 必须 `--click-mode input`（真实鼠标事件）才持续更新。
- 原版侧唯一能推进对白的点是**消息窗 (200,598)**；(640,360) / (640,598) 都不推进。

## 七、素材同版与 patch.xp3 的 6 个同名 TLG

- `fgimage.xp3` 与 loose 树 1556 个 .tlg 名字集合**双向差集 0**，抽样 5 个 SHA-256 全同。
- **例外**：`patch.xp3` 有 6 个**扁平同名但字节不同**的 TLG（めぐる `1503`/`0_1503`，
  太一 `747`/`893`/`0_747`/`0_893`），loose 树无副本；`patch2/3/4.xp3` 无 fgimage 条目。
- **归属：资产/打包问题，不是引擎查找顺序问题。** 引擎 auto path 语义与 upstream 一致
  （后注册覆盖先注册：`cpp/core/storage/StorageIntf.cpp:884-981` 的 `TVPRebuildAutoPathTable` 按
  `TVPAutoPathList` 顺序登记，`cpp/core/tjs2/tjsHashSearch.h:232-257` 同 key 覆盖）。零售按
  `../../../../games-local/sabbat`（后注册优先）、`:221-223`
  （`Storages.tjs` 先行）、`:225-226`（patch 在其后）命中 `archive://patch.xp3/<名>`
  （Frida 运行时实测）；loose 没有 `patch.xp3`，6 个名字全部落到
  `fgimage/２－めぐる/`、`fgimage/９－太一/` 的 base 文件。
- 6 个部件 patch/base 解密解码后均为 TLG5/4ch、尺寸一致，**像素差仅 0.038%–0.111%**
  （260–1547 px）。该量级不可能造成「立绘渲染不出」，且 001 的 `*chapter11` 里这两个角色
  不出场。**在这个优先级判定之前，不能把 めぐる/太一 的像素差异归因到引擎。**

## 八、窗口模式：立绘不渲染的真实原因（已修）

用户在实际窗口运行里看到「点 START 后控制台报错、没有立绘」，而 headless 一切正常。原因是
窗口模式卡在自动路径重建，根本没走到加载立绘：

- **现象**：窗口模式每 3.6 s 打印一次 `Rebuilding Auto Path Table`，`found` 由 49299 涨到
  183820，45 s 仍未过启动画面；headless 只重建一次且 `0ms`。
- **机制**：应用失焦触发 `OnCompact(TVP_COMPACT_LEVEL_DEACTIVATE)`
  （`cpp/core/host/app/Application.cpp:786-805`）清空自动路径表
  （`cpp/core/storage/StorageIntf.cpp:770-777`），下次查找整表重建；而裸名解析依赖的递归扫描
  `TVPAddNestedAutoPathEntries` 每次要遍历整棵 47886 文件，单次 3.6 s。清一次扫一遍，游戏
  永远走不出启动阶段。
- **修复**：递归扫描结果按目录缓存（`cpp/core/storage/StorageIntf.cpp:829-880`）。运行期目录
  内容不变，故缓存无需失效。单次重建降到 511 ms。
- **验证**：窗口模式恢复 ATTENTION → 标题（五角色 E-mote）→ START → 正片；推进后日志出现
  `秀明a_1017` / `秀明a_1876` / `秀明a_1785` 与对应 `_0_` 差分图，与 headless 一致，无错误；
  `ctest` 201/201 通过。

判读纠正一处：走廊画面里的人（走开的男生、右侧看书男生、背景女生）是背景图
`学院_廊下モブa.png` 的一部分，**不是立绘**；真正的 `秀明` 立绘在 `*chapter11:78` 之后才出现。

查找与解码链本身没有缺陷：`fgimage` 1556 个全 TLG5、4 通道、1551 非 POT、0 个 TLG6；
`LoadTLG.cpp` 的 3/4ch+alpha 路径正常、TLG6 分支不适用；本构建唯一渲染器是 software。
松散树也不缺文件：`秀明.stand`、`８－秀明/秀明a.txt`、`秀明a_info.txt`、`scenelist.scn`、
`currev.ini`、`font1_26.tft` 等全部按预期名字存在；`patch/` 下 `.tlg.bin` / `.ks.scn.psb` /
`.txt` 后缀者是解包器留下的副本（魔数均为合法 TLG5/PSB/TLV），对应的无后缀正本树里已有，
**不需要改名**。

## 九、仍未覆盖与当前能力边界

- `.scn` 只 dump 了 001，**002–008 未 dump**，无期望模型。
- 未出场角色：**めぐる / 紬 / 憧子 / 七緒 / 太一 / 越路 / 佳苗**。
- E-mote `motion/*.psb`（title、SD 等）链路**未验**。
- **原版侧仍无法驱动到指定剧情行**：`--gdi` 分支不加载 Frida 脚本，`eval` 与截图不能同进程；
  `probe_eval.js --eval "kag.loadBookMark(0)"` 返回 `Error: system error` 且
  `TVPMainWindow.visible=false`；标题 CONTINUE 为禁用态。
- **采集口径已变，跨侧像素配对当前不具备条件**：oracle 报告记录桌面 2560x1606，本会话桌面
  1536x864；本轮原版窗口 1296x778 vs oracle 帧 1280x720。现有 11 张 oracle 帧彼此在 15–20 s
  内差异 ≤1.6%（静止），与引擎任一已覆盖帧的掩码差异 ≥94.92%、梯度相关 ≈0——**没有一帧可
  与引擎同画面比较**。该限制在原版侧，不在引擎。

## 下一步

1. **补 `.scn` 覆盖面**：002–008 号各 dump 期望模型并取 3–5 帧做同样层树比对，优先 めぐる
   （patch 同名冲突）与一个 E-mote 场景。
2. **打通原版到指定行**：让 `--gdi` 分支能同进程执行 TJS 表达式（或修好
   `loadBookMark`/CONTINUE 驱动），把两侧一起落到 `*chapter11:163`。这是跨侧像素对拍的前置。
3. **重采前固定桌面/窗口尺寸**，把 1280x720 client 写进采集约束，否则口径不可比。
4. 6 个 patch 版 TLG 若要参与判定，先把它们解到 loose 的嵌套路径（**不能**只丢进
   `../../../../games-local/sabbat`：repo 先递归登记 project dir 的 basename，随后
   `fgimage/<角色>/` 会以同 key 覆盖）。

## 风险

- 原版反调试、汉化插件会改变渲染与文本；只把它当 oracle，不据此反推内容。
- 存档/脚本状态会让同一操作序列走到不同行；必须用干净 `savedata` 快照（只留 `.cfu`）。
- 人物待机动画（眨眼/呼吸）会让逐帧差爆炸；用多帧取最相似或受控 A/B。
- 版权：截图与解包素材只放 `out/`，不提交。

## 证据入口

```sh
python out/scripts/repro_char_frame.py both   # 引擎主驱动：clean + save-continue，种子 20261205
python out/scripts/deliver_frames.py          # 会变化的交付帧（std 49.93/54.88/49.09/50.34，BMP+PNG）
python out/scripts/pair_informative.py        # 跨侧配对，含 MIN_STD=28 退化帧过滤
```

窗口模式复现（第八节）：

```sh
out/windows/debug/bin/krkr2/krkr2.exe --game games-local/sabbat -readencoding=Shift_JIS
# 注意：窗口模式日志走 stdout，headless 走 stderr；--rpc=stdio 会强制 headless
```

报告：`out/imgdiff/charframe/REPORT.md`、T3 报告与 oracle 报告在同批产物内。工具侧未提交改动：
`tools/reference-exe/frida/run.py`（`--gdi` 零注入抓帧、`--click-mode input`、1280x720 client
强制、判活/杀进程修复）与 `tools/reference-exe/frida/src/m0_frame.ts`（槽位全挂+设备出参校验、
只在 Present 抓帧、Reset/Release 记录）。逐轮过程记录见
[同目录 .log.md](2026-12-05-sabbat-character-frame-diff.log.md)，默认不加载。

## 十、2026-12-06 无头 game-smoke 回归

新增 `tests/smoke/games/sabbat/` 数据条目（解包树形态），一条命令跑通「启动 → 标题 →
START → `001.共通－オナニーマスター.ks` `*chapter11:107`」，22 步全过、退出码 0：

```sh
python tests/smoke/core/run_game.py sabbat --source games-local/sabbat
```

- 位置（`world_object.player.*`，`eval` 记进报告）：`5 → 29 → 53 → 107`，
  `curLabel=*chapter11`、`curStorage=001.共通－オナニーマスター.ks`；`kag.conductor` 全程 `start.ks:43`。
- 画面：`out/game-smoke/sabbat/shot-19-scene-stand.png` 与上一轮 `out/imgdiff/charframe/clean/F_071.bmp`
  **逐字节相同**（PNG sha256 `d7497656…`），即 `*chapter11:107` 的立绘合成与 12-05 证据一致。
- `checkpoint` 区域 `[0.34,0.02,0.53,0.74]` 哈希
  `f3324e5cc24295d96046ad44bc41abd3404e98b0101243e110f5bada345b10b1`，两次独立运行
  （每次清掉副本 `savedata/`）一致，已回填进 `steps.json`。

### 本轮唯一的行为差异：编码参数，不是立绘链路

不传 `-readencoding=Shift_JIS` 时，`秀明` 在图层树里照样是 `visible=true`、`opacity=255`、
`hasImage=true`（`表-背景`），软件帧里却没有人物。`out/tmp/stand-probe/` 的 A/B：

| 引擎参数 | `*chapter11:82` 帧 |
|---|---|
| 无 | 无立绘绘制（与 107 行同） |
| 仅 `--renderer=software` | 同上，无立绘 |
| 仅 `-readencoding=Shift_JIS` | 立绘正常 |
| 两者都有（12-05 驱动口径） | 立绘正常 |

即 `cpp/core/storage/text/TextStream.cpp:50-63` 的 uchardet 自动识别对本作至少一个文本素材判定错误，
图层建出来但没有像素。该参数不是「只给原版 exe」的口径：解包树无 BOM 时同样需要，当时写进
`steps.json` 的 `engine_args`。待查：具体哪个文件被误判（候选 `fgimage/８－秀明/*_info.txt` 一类），
以及误判是否影响其他立绘与贴图。

2026-12-06 更新：统计检测已换成[文本编码识别](../../../../docs/subsystems/text-encoding.md)
的确定性检测（假名与常用字打分区分 cp932 / gb18030 / big5）。`fgimage/*/*_info.txt`、
`main/imagenamemap.csv` 等原本摇摆的素材现在全部判为 cp932；`steps.json` 去掉
`-readencoding=Shift_JIS` 后重跑 22 步通过、退出码 0，逐帧哈希与带参数重跑一致
（检查点 `2786980743623322070`）。误判不影响其他立绘的结论可以撤掉，改由下面的逐帧证据
继续约束。实现与边界见
[用确定性编码检测取代 uchardet](../../implemented/bug-fix/2026-12-06-text-encoding-detection.md)。

引擎身份：`out/windows/debug/bin/krkr2/krkr2.exe`，2026-12-06 14:14 构建，sha256
`1bc77f960fcb5c6d1a94b62599743f25e3f3520efe07181dc3830f5f9cb3568a`。该构建的源码树里
`cpp/plugins/motionplayer/PlayerDrawDispatch.cpp` 有他人未提交改动（非本轮产物），结果按该工作树解释。

### 工具侧改动（随本轮 smoke 一起做）

- 归档哈希默认严格：不符即 `skipped` 并提示 `--unstrict-archives`；加上后继续运行，实际哈希写进
  `steps-report.json` 的 `archives`。
- `run_game.py` 支持解包目录：顶层无 `*.xp3` 时整树复制并排除 `savedata/`，`smoke-manifest.json`
  记 `mode: directory` 与文件数；`DEFAULT_ENGINES` 的 Windows 路径修正为
  `out/windows/debug/bin/krkr2/krkr2.exe`（旧值少了目录，自动找引擎必然失败）。
- `run_steps.py` 透传 `steps.json` 的 `engine_args`、落盘 `engine.err.log`；`wait_layer` 超时改判失败
  （此前静默通过，后续点击落空才报错）。
- `krkr2_headless.client.__exit__` 容忍显式 `quit` 之后的 `OSError`（此前会把整轮结果变成 traceback）。
- 单测 86 项通过：`python -m unittest discover -s tests/python/smoke -p "test_*.py"`。

仍未覆盖：存读档、标签页、音频、E-mote 与 002–008 号剧本（与第九节一致）。
