# 自制 ImageOps 渲染回归

场景只使用自制色块，不包含商业游戏。使用真实 Window/Layer、`perspective.dll` 插件和
软件渲染管理器运行四种 stretchCopy、doBoxBlur、affineCopy 与 perspectiveCopy。

```sh
python tools/game-smoke/repros/imageops_repro.py /path/to/krkr2 out/imageops-runtime --capture
```

`--capture` 要求使用 `KRKR2_ENABLE_UI_TEST_DRIVER=ON` 的显式测试构建。
Linux 可用 `LIBGL_ALWAYS_SOFTWARE=1 ALSOFT_DRIVERS=null xvfb-run -a`；Windows CI
在隔离 runtime 目录使用既有固定哈希 Mesa，不修改系统 OpenGL。
不传 capture 时仅验证图层像素与正常退出，不能声称最终 Cocos 帧已检查。

控制器为每个配置建全新目录，并通过 `--renderer` / `--software-texture` 一级参数启动；不写任何偏好 JSON。
每项操作检查四个不靠边界的已知不透明像素（RGB 和 alpha）；合成图层导出 BMP 后，
控制器重新解码并检查 28 个样本和未绘制区保护像素。
颜色的 R/B 相同，用于隔离软件合成路径的原始通道顺序；这不验证通道交换。

capture 模式还要求驱动报告实际管理器与请求一致、唯一序号的 capture-saved 完成回执、
实际 PNG 中每种场景颜色至少有 16 个像素，防止空帧或未绘制的启动器被误认为通过。
PNG 仍应实际查看，不能把颜色数量当作完整布局/边缘逐字节比对。

报告保存 exe、脚本、图片哈希、操作事件、退出码与 forced_stop。成功必须完成全部操作、
无脚本错误、正常退出 0；任何超时强停都失败。原始 process.log、imageops.bmp 与 ui-frame.png
留在各目录。仅固定不透明区域的检查不代表 alpha 混合、字体、所有 GPU 插值边界或真实游戏验收。

`PerspectiveAlphaBlend_a` 在混合前按 RGB×255/256 截断，**软件与 GPU 两个后端
都是如此**（软件是 `tvpgl.h` 的 `TVPMulColor`，GPU 是 `gpu_blend2.frag` 的
`mulColorFac`），所以 alpha=255 的非零色块也会少 1：64→63、160→159。期望值一律
按这条截断公式固定，不存在"软件才减 1"的分支，也不使用像素容差。

早期版本靠 `imageops-renderer-software.txt` 标记区分渲染器，但 `window_parity`
不创建该标记，而 `--renderer` 是 parser 级参数、`System.getArgument` 取不到值，
于是软件后端按未截断值断言、`verify("perspective")` 抛异常，面板在 `copyRect`
之前就中止，导致两帧都不可比。现已改为一律按截断值期望。

GPU 顶点透视路径的几何门限单独声明：`max_delta <= 8`、超阈(>1) `<= 0.1%`，
依据是软件用 double 反投影 + 1/32 量化而 GPU 只有 float。这是几何场景的例外，
不适用于上面的颜色断言。
Linux workflow 用普通应用显式传 `--renderer software` 构建并运行此探针，默认不启用测试驱动。

捕获模式还会依次提交 65×33、66×33、129×65、65×33 和同尺寸 `assignImages` 替换画面，
检查每轮独立事件、BMP 三个取样点及窗口中的主色和右边界标记，并记录逐轮图片哈希。
这覆盖奇数宽度、相同物理上传宽度中的逻辑尺寸变化、重复尺寸和内容更新；原算法图保存为 `ui-imageops.png`，五张追加帧为
`ui-presentation-1.png` 至 `ui-presentation-5.png`，`ui-frame.png` 是驱动最近一次捕获。
独立的引用寿命测试另检查同尺寸 GPU 适配器使用的先 retain 后 release 规则。

追加呈现阶段使用不透明主层，以确定的颜色检查上传、裁剪和复用；初始算法场景仍使用透明主层。
66×33 阶段最右一列有独立色标，要求真实窗口截图包含该列的高覆盖样本，防止纹理复用后仍沿用旧逻辑裁剪。

单像素边缘经 Cocos 线性采样后不保证出现纯色，截图按几何覆盖检查：主体 G=64、
边列 G=208；旧 65 列裁剪最多混入半个新增 texel（G≤136），要求 G≥180、R/B≥200
意味着超过 80% 边列贡献。仅统计画面右侧两逻辑列的中央竖带，排除宿主 UI，
至少 16 个样本；BMP 中最右列仍精确等于 (224,208,224)。Python 用例明确拒绝半覆盖和亮色 UI。

`--capture --profiles` 扩展为八个独立进程：软件 none/halfline/lz4/lz4+tlg5/未知值，
OpenGL none/half/未知值。未知值必须回退 none；每组从 BMP 重载静态纹理并检查四个内点，
同时保留全部七项算法、28 个 BMP 样本、保护像素与五轮呈现验证。
报告记录驱动观察的存储工厂、实际纹理上限和 ARB_copy_image 状态，禁止缺失或重复字段。
GL half 设置 512 上限，并在 Linux 禁用四个 copy_image 扩展以覆盖回退路径；
MSVC 原实现忽略扩展开关，因此 Windows 不断言其关闭。
这里检查工厂选择与实际输入路径，不保证每张纹理的内部编码；ETC2/PVRTC 另需合适设备验收。

存储探针同时重载 64×64 和 128×128 非纯色图；后者越过 GL half 的 64 阈值，实际执行 128→64 缩减，并检查四个象限内点。
