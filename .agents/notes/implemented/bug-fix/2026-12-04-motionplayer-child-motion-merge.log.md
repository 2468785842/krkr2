# 证据与过程记录：motionplayer 立绘与五官不出画

配套正文：[2026-12-04-motionplayer-child-motion-merge.md](2026-12-04-motionplayer-child-motion-merge.md)。
本文件按需追溯，默认不加载。

## 一、子 motion 合并前后指标

| 指标 | 合并前 | 合并后 |
|---|---|---|
| `preparedRenderItems` | 17 | 299（游戏）/ 199（仓库样例） |
| 其中图标项 `src/...` | 0 | 39 / 28 |
| paintBox 有效项 | 0 | 255 / 155 |
| `renderAccurateSla` 实际绘制 | 0 | 31 / 5 |
| 目标图层子层数 | 0 | 440 |

## 二、参数表修复的效果分解

归因必须分开，避免按错误因果排查：

- `params` 15 → 9：来自「只取当前 clip」自己的 `parameter[]`。
- `paramNodes` 118 → 81、`paramOOR` 118 → 0、`全身変形基礎` `paramOOR` 58 → 0、
  `全体構造` `paramOOR` 25 → 0：来自「不再伪造默认索引 0」，未标注节点不再被计入参数节点。
- `■鼻`/`鼻_le` 等未标注容器由 `p0 id=head_UD tick=30` 变为 `p=-1`（走时间轴）。

`logEmoteInitDiagnosticsOnce` 曾把 `emptySrc` 与越界累加进同一个 `paramOOR`，所以旧记录
「`paramOOR=25`」不等于 25 个节点全部越界；现拆成 `paramOOR={}` 与 `emptySrc={}`。

## 三、画布外 clip reject 的数值闭环（证明不是缺陷）

`paintBox = dam ∘ 子节点局部四边形`，`dam` 由游戏每帧经 `setDrawAffineTranslateMatrix`
传入，日志形如 `motion debug: dam=[0.5556,0,0,0.5556,tx,ty]`（`0.5556 = 1/1.8`）。

用第一帧反解嘴局部四边形左上角 `(-30.6,-149.4)`：

| `dam` 平移 | 预测 | 实测 |
|---|---|---|
| `(10,774)` | `(-7,691)` | `[-7,691,28,714]`（merge firstBox，精确） |
| `(1270,810)` | `(1253,727)` | `[1255,727,1289,750]`（±2px） |
| `(1090,630)` | `(1075,547)` | `[1075,547]` |

开场 `dam` 平移被动画化：左 `190,594 → 10,774`（Δ `-180,+180`），右
`1090,630 → 1270,810`；随后每帧 ±2.88。嘴是脸上最低元素，先越过画布边界，眼睛与腮红
仍在内 —— 这就是「只看得见眼睛+腮红、嘴被裁」。

「-3px/帧」不是矩阵累加：78 次 prepare 的 `accurate items=191` 恒定；框步长恰等于 dam
平移步长 2.88（打印取整为 3）；同一 `dam` 下重算稳定；子 root 的 `cr.delta.posX` 是赋值
语义（`PlayerUpdateChildMotion.cpp:466-517`），Phase2 每帧重建。

## 四、draw 拷贝失败的证据

`skipCopy` 的 6 个 item 精确为：`src/face_mouth/icon1`、`src/face_nose/icon1`、
`src/face_eyebrow_l/icon1`、`src/face_eyebrow_r/icon1`、`src/face_eye_mabuta_l/icon1`、
`src/face_eye_mabuta_r/icon1` —— 全部 `meshType=1` 但 `meshDiv=(0,0)`、`meshPoints=0`，
而 `corners` 有效（mouth `corners=[173.9,511.4,207.2,511.6,207.1,533.8,173.8,533.6]`、
`clip=[173,511,208,534]`）。

三个拷贝分支（`PlayerRenderTargets.cpp:1043-1076`）都不满足：`AffineCopy` 需
`meshType==0`，两个 mesh 分支需 `meshDiv>=2` 且 `meshPoints` 非空 → `copied=false` →
`skipCopy`，图层已 `SetVisible(true)` 但位图为空。

黄金 JSON 佐证：这些节点 `meshTransform=1`（能力上限），但**被选中帧的 `mesh.bp` 为空**。

管线级结果：`skipCopy` 6 → 0（多帧均为 0）；rendered 面部 key 11 → 17，新增正好上述 6 个，
原有 key 一个不少；8 个 face item 的 `paintBox` 与修复前逐值相同（`face_mouth
[173,511,208,534]`、`face_nose [184,501,197,516]`、`face_eyebrow_l [143,461,189,498]`、
`face_eyebrow_r [192,462,239,498]`、`face_eye_mabuta_r [194,480,238,523]`、
`face_eye_mabuta_l [144,480,188,523]`、`face_eyebrow_l_kage [143,467,189,498]`、
`face_eyebrow_r_kage [192,468,239,498]`）。

## 五、同帧像素 A/B

做法：只 `git stash push` 本修复的两份文件构建 baseline，用**完全相同**的
`out/t7-cmds.txt` 与同一隔离副本抓帧，再 `git stash pop` 恢复并全量重建。三次 shot 在两版
落到**完全相同的 frame serial（292 / 412 / 528）**，差异只能来自构建。

serial 292 · Chocola（新增 212 px / 移除 3 px）：

| n | 位置 | baseline 均值 | fixed 均值 | 判定 |
|---|---|---|---|---|
| 64 | `(131,565)-(154,577)` | `(164.4,121.3,129.0)` | `(96.0,42.6,42.0)` | 右眼下睑描边 |
| 63 | `(85,561)-(106,571)` | `(172.1,121.5,127.7)` | `(92.0,37.3,35.7)` | 左眼下睑描边 |
| 21 | `(90,543)-(108,547)` | `(121.5,91.5,98.3)` | `(85.0,57.3,68.6)` | 左眼上睑褶 |
| 16 | `(133,548)-(147,549)` | `(114.9,84.6,92.6)` | `(69.3,44.6,58.7)` | 右眼上睑褶 |
| 11 | `(111,590)-(119,592)` | `(254.0,243.0,220.8)` | `(239.8,193.6,176.4)`，最暗 `(188,84,72)` | 嘴线 |
| 7 | `(94,579)-(100,579)` | `(253.9,218.7,196.3)` | `(171.1,94.0,81.4)` | 鼻影 |

serial 292 · Vanilla（新增 198 px）：`(1139,618)-(1147,618)` n=9
`(254.0,212.3,189.3) → (163.8,93.8,129.6)` 嘴线；`(1193,602)-(1202,611)` n=29
`(239.5,221.4,218.9) → (169.8,127.8,157.4)` 眼下睑描边。

非面部对照 `ctrl-hair`、`ctrl-dress` 两版**逐像素相同（0 changed px）**；serial 412/528
复现同一结论（Chocola 218 px、Vanilla 202 px，方向一致），排除抖动与姿势差异。

`face_eye_mabuta` 修复前也被 skipCopy 却「眼睛看着正常」：修复后 mabuta 先画、
`_kage` 后画覆盖几乎同一区域，即以前眼睑描边缺失被阴影层掩盖，属观感巧合。

## 六、命令、退出码与构建身份

- 全量构建 `cmake --build --preset "Windows Debug Build"` exit 0；修复版 exe sha256
  `22C1B06676D1659DF72B323C411854F898D98277F086489156FE902558A21E7E`，t2-only baseline
  `510E4224990F086351DE5C77BE2B00B181F3001B3F567476562A0E07D5DC19DD`。
- `motionplayer_blink_tests.exe --reporter compact` exit 0：`All tests passed (413
  assertions in 37 test cases)`。
- `ctest -N -I 155,191` → 37 个；`-I 151,154` → 4 个，两者 `--output-on-failure
  --no-tests=error` 均 exit 0；`ctest -R motionplayer --no-tests=error` exit 8
  （按用例名匹配，二进制名不是用例名）。
- 构建必须先 `vcvars64.bat`，否则 `C1083: 'cstring'`；并行构建偶发
  `LNK1236: corrupt or invalid COFF sections`，删对应 `.obj` 重建即可。
- `KRKR2_MOTION_DEBUG_RECT=1` 会往目标图层写红块，位置 `(330..397, 668..689)`，与面部区
  `x∈[85,155]、y∈[561,592]` 不重叠；做像素对照前须确认红块不覆盖比较区。
- `step 240` 之后连续 click 会 `step: engine closed the channel`（exit 4294967295），
  baseline 与 fixed 都出现，属系统性挂起；验证一律拆短序列并清理残留进程。

`hasImage=0` 属正常：`GetHasImage()` 判的是目标合成图层自身（`cpp/core/visual/LayerIntf.cpp:2501`），
本作立绘由 440 子层合成，父层不持位图。
