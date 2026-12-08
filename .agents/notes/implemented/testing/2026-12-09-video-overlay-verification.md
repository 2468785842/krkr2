# 视频叠加层如何验证：截帧含 overlay 与不依赖 Timer 的夹具

Status: implemented

把"视频叠加层真的被 GPU 呈现画出来"从"无法验证"变成可复现回归。范围只有 macOS SDL3 宿主；
不涉及 Windows/Android，也不改视频解码本身。

## 问题

t8 的全量回归里视频叠加层拿不到可判读数据：`KRKR2_CAPTURE` 的截帧只重绘引擎图层源纹理，
视频与光标不在结果里；旧 `fixtures/video` 用 TJS `Timer` 推相位，而虚拟时钟下 Timer 不回调，
根本没有视频帧到达播放器。两条叠加导致"两组 `max_delta=0`"其实是"都没画"。

当时我据此写了"GPU 呈现路径根本不画视频"，**这个定性是错的**：`PresentGpu`（`SdlHost.cpp`）末尾
调用 `DrawVideoGpu`/`DrawCursorGpu`，`DrawVideoGpu` 用 `video->gpuPicture` 走 `PresentInto`，
`gpuPicture` 由 `PresentVideoGpu` 产生、调用点在 `if(window->gpuMode)` 分支里。错因是只看了
`Present()` 的 `if(gpuMode){PresentGpu(swap); return;}` 早退分支就下结论，没有读 `PresentGpu` 内部。
教训：**"早退之后那段没执行"这类判断，必须读到被调用函数的函数体，不能停在调用点。**

## 已落地

| 能力 | 实现 |
|---|---|
| 截帧含 overlay | `KRKR2_CAPTURE_OVERLAY`（默认关）：软件路径在 renderer 目标纹理上按同一 letterbox 比例补画 `video->picture` 与虚拟光标；GPU 路径在 `CaptureGpu` 的 `PresentHandleInto` 之后复用 `DrawVideoGpu`/`DrawCursorGpu`（目标换成离屏 RGBA8） |
| 不依赖 Timer 的夹具 | `tools/game-smoke/repros/fixtures/video-overlay/startup.tjs`：启动即 `open+play`，无 Timer |
| 无 ffmpeg 的素材 | `tools/game-smoke/core/raw_yv12_avi.py`：现场写 raw YV12 AVI，左半/右半各一色，便于断言"画在哪、什么颜色" |
| 一条命令验证 | `tools/game-smoke/repros/video_overlay_repro.py`（已注册 ctest `video-overlay-runtime`） |
| 走窗口对拍 | `window_parity.py --env KRKR2_CAPTURE_OVERLAY=1 --window-max-delta 80 --window-max-ratio 0.01` |

## 手工容器格式的坑（按规范直觉推理会错）

1. **YV12 的平面顺序是 Y-V-U**，不是 Y-U-V（后者是 IYUV）。写成 Y-U-V 时解码不报错，但红蓝互换：
   我第一版把左侧蓝色 `(0,1,254)` 解成了 `(206,0,0)`。
2. **必须包一层 `LIST('movi')`**：直接写裸 `movi` chunk，引擎的 AVI 读取器直接拒绝（`open` 不抛错，
   但 `originalWidth/Height` 为 0）。
3. 头部用**已验证样本的 200 字节模板内嵌**（RIFF + `AVI ` + `LIST('hdrl')`），只 patch
   `avih.dwTotalFrames`（模板内偏移 36）与 RIFF/movi/idx1 大小；逐字段按规范重推不可靠。
4. idx1 每条 16 字节、flags 用 `0x10`（关键帧）。

## 判定口径（视频场景独立阈值，不并入全局 0.1%）

构建 `team-verify-t28`（sha256 前缀 `54d392a3`）实测：窗口帧 `max_delta=70`，超阈（>1）
`2048/294912 = 0.694%`，差异包围盒 `[380,64,388,320]` 即 **8px 宽竖带**（左右半色分界处）；
超阈（>80）为 0。故判据：单通道差 ≤80、超阈（>80）占比 ≤1%、差异只能落在宽度 ≤16px 的边界带内。
成因是 GPU 呈现"CPU 先转 RGB 再 Linear 采样"与软件后端"SDL 逐 texel 转换后插值"的边界差异，
与 t4 记录的整窗 0.6%、max_delta=61、8 列平滑带同源，属硬边界而非缺陷。

## 交叉校验（方法论）

同一场景两套取帧路径数值逐项一致，说明截帧的 overlay 合成与真实窗口等价：

- 本截帧路径：hw `left=(0,1,253) right=(1,255,4)`、`max_delta=70`、`over=0/294912`；
- 真实窗口按窗口 id 抓帧（另一人独立实现）：`5440` 红 / `5355` 绿样本、同样的左右半色与 `max_delta=70`。

因此视频验收以后可以用快路径（截帧 + 对拍），不必依赖 `screencapture`。反向结论同样重要：
**"整窗 max_delta=0" 不能当作"画对了"的证据**——必须先证明目标矩形里有正确颜色（本探针同时打印
左右半色与背景色，并要求二者不同）。

## 窗口对拍与合成输入的前提：窗口必须有焦点

`KRKR2_AUTOKEY` / `KRKR2_AUTOCLICK` 在**未获焦**的窗口上是空操作：宿主失焦时
`SetFocused(0)`，`GetWindowActive()` 为假，`HandleKey`/`HandleButton` 直接返回。
直接 spawn 引擎（不经过 LaunchServices）时窗口通常拿不到焦点，于是"用合成键推进到对话"
变成空操作，两个后端都停在启动画面，`max_delta=0` 的"一致"其实是"都没动"。

我此前在 tslm 上跑的窗口对拍（`--frames 120 --key return`）就踩了这条：截到的参考帧均值
RGB≈243、与 `run_steps` 的 title（183.6）/dialog（25.5）都不同，是启动期的"諸注意"白屏——
那份 PASS 只说明两端白屏一致，不覆盖标题与对白内容。**步骤级内容覆盖靠 `run_steps` 的
headless 对比（不受焦点影响）；窗口级只证明呈现路径一致。**

现在 `window_parity.py` 在给了 `--key`/`--click` 时自动跑一份**无输入基线**：窗口帧完全相同
就判 `input 合成输入改变画面: FAIL` 并在报告写 `input_effect`；确实不需要输入时用
`--no-input-check` 显式跳过。需要真实焦点时按 `open -n <bundle> --args …` 启动、环境变量用
`launchctl setenv` 传（`open` 不继承当前进程环境）。

不受影响的用例：`video_overlay_repro.py`（启动即播放，无合成输入）与 blend-matrix（静态场景），
它们的窗口数据也分别与真实窗口抓帧/既有基线一致。

## 陈旧产物导致的假通过

探针最初用 `process.wait(timeout=120)` 等引擎退出，但截帧模式的宿主截完帧不退出，于是每路挂满
120s（ctest 报 Timeout 的成因之一）；更隐蔽的是：如果上一轮截帧文件还在，等文件出现的逻辑会立刻
命中旧文件，1.3 秒就"通过"。现在两处都修了：先删本轮的 `*-window.bmp`/`*-reference.bmp`，
再等两份 BMP 落地且大小稳定后主动结束进程。**这条适用于所有"等产物出现"的探针**：先清旧产物，
再判新产物。

## 后续（集成时检查）

- `CaptureOverlayEnabled()` 目前直接读 `std::getenv`；t34 正在建统一开关解析
  （`ParseEnvSwitch`：未设置/空串/空白=Unset、`0/false/off/no`=Off 大小写不敏感、其他非空=On）。
  t34 落地后要把这个开关收编到同一套，否则会出现两套语义不一致的 env 开关。
- 若将来视频解码路径改动（IYUV→RGBA32 的转换位置、滤镜），需重跑本探针确认边界带宽度没有扩大。

## 证据入口

`out/video-overlay/`（探针输出，含两后端窗口帧与日志）、`out/t28/wp-video/`（window_parity 报告）、
ctest 的 `video-overlay-runtime`。
