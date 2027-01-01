krkr2_add_catch2_tests(texture_presentation_tests
    SOURCES texture_presentation_test.cpp texture_storage_settings_test.cpp
            android_first_frame_test.cpp
    INCLUDES ${CMAKE_SOURCE_DIR}/cpp/core/visual
    ${CMAKE_SOURCE_DIR}/cpp/core/host/sdl3
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/font
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/image
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/image/texturecodec
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/loader
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/layer
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/render
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/render/blend
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/window
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/transition
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/video)

# 码点迭代是纯头文件逻辑，验证代理对合并与孤立代理的边界。
krkr2_add_catch2_tests(character_code_tests
    SOURCES character_code_test.cpp
    INCLUDES ${CMAKE_SOURCE_DIR}/cpp/core/visual
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/font
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/image
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/image/texturecodec
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/loader
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/layer
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/render
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/render/blend
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/window
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/transition
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/video ${CMAKE_SOURCE_DIR}/cpp/core/tjs2)

# 字体文件内存镜像缓存：条目/字节硬上限、被持有项不可淘汰、映射代次失效。
# 文件版本与缓存不依赖 tjs/FreeType，platform 与 full 作用域都可运行。
krkr2_add_catch2_tests(font_image_cache_tests
    SOURCES font_image_cache_test.cpp "${KRKR2CORE_PATH}/visual/font/FontImageCache.cpp"
    INCLUDES "${KRKR2CORE_PATH}/visual/font" "${KRKR2CORE_PATH}/common")

# 下面五个目标要构造真的引擎对象（tTVPCharacterData、图集、字体系统），因此
# 会经 CharacterData.h -> tjs .h -> tjsString.h 引入 fmt。fmt 只在 vcpkg 的
# engine feature 里，而 platform 作用域用 -DKRKR2_BUILD_APP=OFF 且只装轻量依赖，
# 既装不到 fmt 也不需要这些用例，所以只在 full 作用域登记——否则 platform 作业
# 构建它们会直接缺 fmt 头，而漏建又会给它们注册 *_NOT_BUILT 占位用例判失败。
if(KRKR2_TEST_SCOPE STREQUAL "full")
# G5-B1b：字形身份号（B2 图集的键）与文字路径的裁剪/取源几何。
# 用例要构造真的 tTVPCharacterData（ctor/dtor 在 CharacterData.cpp），所以链
# core_visual_module；Blur/Bold 的像素搬运走 tvpgl 的软件函数指针，夹具自己调 TVPInitTVPGL()。
krkr2_add_catch2_tests(glyph_identity_tests
    SOURCES glyph_identity_test.cpp
    LIBRARIES krkr2core
    INCLUDES "${KRKR2CORE_PATH}"
        "${KRKR2CORE_PATH}/visual" "${KRKR2CORE_PATH}/visual/font"
        "${KRKR2CORE_PATH}/visual/image" "${KRKR2CORE_PATH}/visual/layer"
        "${KRKR2CORE_PATH}/visual/render" "${KRKR2CORE_PATH}/visual/window"
        "${KRKR2CORE_PATH}/tjs2" "${KRKR2CORE_PATH}/common")

# G5-B2：页式字形图集（装箱/gutter、LRU 复用、页降级、整清、预算）与软件纹理的
# 子矩形写入回归。用软件纹理当页，不需要 GPU。
krkr2_add_catch2_tests(glyph_atlas_tests
    SOURCES glyph_atlas_test.cpp
            "${CMAKE_SOURCE_DIR}/tests/unit/support/cpu_texture.cpp"
    LIBRARIES krkr2core
    INCLUDES "${KRKR2CORE_PATH}"
        "${KRKR2CORE_PATH}/visual" "${KRKR2CORE_PATH}/visual/font"
        "${KRKR2CORE_PATH}/visual/image" "${KRKR2CORE_PATH}/visual/layer"
        "${KRKR2CORE_PATH}/visual/render" "${KRKR2CORE_PATH}/visual/window"
        "${KRKR2CORE_PATH}/tjs2" "${KRKR2CORE_PATH}/common"
        "${CMAKE_SOURCE_DIR}/tests/unit/support")

# t30：WIN32 系统字体候选（msyh.ttc 覆盖）与「雅黑优先、黑体兜底」的选择语义。
# 非 Windows 上退化成占位用例（macOS/Linux/Android 走系统字体发现，路径不同）。
krkr2_add_catch2_tests(font_candidates_tests
    SOURCES font_candidates_test.cpp
    LIBRARIES krkr2core
    INCLUDES "${KRKR2CORE_PATH}"
        "${KRKR2CORE_PATH}/visual" "${KRKR2CORE_PATH}/visual/font"
        "${KRKR2CORE_PATH}/visual/image" "${KRKR2CORE_PATH}/visual/layer"
        "${KRKR2CORE_PATH}/visual/render" "${KRKR2CORE_PATH}/visual/window"
        "${KRKR2CORE_PATH}/tjs2" "${KRKR2CORE_PATH}/common")

# t10：iTVPTexture2D 的释放队列（RecycleProcess）。用例只构造最小的
# iTVPTexture2D 子类，不碰设备/Window，但符号来自 RenderManager.cpp，所以要链
# krkr2core，并因此和下面几项一样只进 full scope。
krkr2_add_catch2_tests(texture_recycle_tests
    SOURCES texture_recycle_test.cpp
    LIBRARIES krkr2core
    INCLUDES "${KRKR2CORE_PATH}"
        "${KRKR2CORE_PATH}/visual" "${KRKR2CORE_PATH}/visual/font"
        "${KRKR2CORE_PATH}/visual/image" "${KRKR2CORE_PATH}/visual/layer"
        "${KRKR2CORE_PATH}/visual/render" "${KRKR2CORE_PATH}/visual/window"
        "${KRKR2CORE_PATH}/tjs2" "${KRKR2CORE_PATH}/common")

# t39：字体系统必须能在没有 Window/Layer 时就绪（无窗 `new Font()` 段错误的回归）。
krkr2_add_catch2_tests(font_system_bootstrap_tests
    SOURCES font_system_bootstrap_test.cpp
    LIBRARIES krkr2core
    INCLUDES "${KRKR2CORE_PATH}"
        "${KRKR2CORE_PATH}/visual" "${KRKR2CORE_PATH}/visual/font"
        "${KRKR2CORE_PATH}/visual/image" "${KRKR2CORE_PATH}/visual/layer"
        "${KRKR2CORE_PATH}/visual/render" "${KRKR2CORE_PATH}/visual/window"
        "${KRKR2CORE_PATH}/tjs2" "${KRKR2CORE_PATH}/common")
endif()

if(KRKR2_BUILD_APP)
    krkr2_add_catch2_tests(pvrtc_decoder_tests
        SOURCES pvrtc_decoder_test.cpp ${CMAKE_SOURCE_DIR}/cpp/core/visual/image/PVRTCDecoder.cpp
        INCLUDES ${CMAKE_SOURCE_DIR}/cpp/core/visual
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/font
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/image
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/image/texturecodec
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/loader
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/layer
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/render
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/render/blend
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/window
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/transition
    ${CMAKE_SOURCE_DIR}/cpp/core/visual/video)
endif()

if(TARGET krkr2)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME menu-item-runtime
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/smoke/repros/menu_item_repro.py
            --engine $<TARGET_FILE:krkr2>
            --output-dir ${CMAKE_BINARY_DIR}/menu-item)
    set_tests_properties(menu-item-runtime PROPERTIES TIMEOUT 90 LABELS "integration;visual")

    if(WIN32)
        file(TO_CMAKE_PATH "$ENV{WINDIR}/Fonts" system_fonts)
        add_test(NAME font-replace-runtime
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/smoke/repros/font_replace_repro.py
                --engine $<TARGET_FILE:krkr2> --output-dir ${CMAKE_BINARY_DIR}/font-replace
                --regular "${system_fonts}/arial.ttf" --bold "${system_fonts}/arialbd.ttf" --family Arial)
        set_tests_properties(font-replace-runtime PROPERTIES TIMEOUT 60 LABELS "integration;visual")
    endif()

    add_test(NAME windowex-lifetime-runtime
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/smoke/repros/windowex_lifetime_repro.py
            --engine $<TARGET_FILE:krkr2>
            --output-dir ${CMAKE_BINARY_DIR}/windowex-lifetime)
    set_tests_properties(windowex-lifetime-runtime PROPERTIES TIMEOUT 35 LABELS "integration;plugin")

    # 左裁剪字形的列偏移回归：同一字形画两行（一行被裁剪），逐列比对。
    # 修复前 InternalBlendText 漏了 srect.left，这里会有 23 列不一致。
    add_test(NAME glyph-clip-runtime
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/smoke/repros/glyph_clip_repro.py
            --engine $<TARGET_FILE:krkr2>
            --output-dir ${CMAKE_BINARY_DIR}/glyph-clip)
    set_tests_properties(glyph-clip-runtime PROPERTIES TIMEOUT 60 LABELS "integration;visual")

    # 彩色字形（numcolor > 256，RGBA 源）：三种 DrawFace 分别走 GPU 的
    # AlphaBlend_d / AlphaBlend_a / AlphaBlend，逐像素与 tvpgl 公式核对。
    add_test(NAME colored-glyph-runtime
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/smoke/repros/colored_glyph_repro.py
            --engine $<TARGET_FILE:krkr2>
            --output-dir ${CMAKE_BINARY_DIR}/colored-glyph)
    set_tests_properties(colored-glyph-runtime PROPERTIES TIMEOUT 120 LABELS "integration;visual")

    # FillColor 在 opa<255 时漏设 opacity：三带取值必须符合整数公式且可复现。
    add_test(NAME fillcolor-opa-runtime
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/smoke/repros/fillcolor_opa_repro.py
            --engine $<TARGET_FILE:krkr2>
            --output-dir ${CMAKE_BINARY_DIR}/fillcolor-opa)
    set_tests_properties(fillcolor-opa-runtime PROPERTIES TIMEOUT 120 LABELS "integration;visual")

    # SD 转场（ConstAlphaBlend_SD/_a/_d）：引擎只用 tTVPCrossFadeTransHandler 派发，
    # 需要 RPC 逐帧 update() 推进相位。证据分级走 backend_evidence（t44/t45）：
    # 有 GPU 的机器记 gpu 级、只有软件渲染器的 CI 记 software 级；像素判据不变。
    # 不加 --require-gpu，避免 GPU 缺失（Linux/Windows CI）时把环境差异判成缺陷。
    add_test(NAME sd-transition-runtime
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/smoke/repros/sd_transition_probe.py
            --engine $<TARGET_FILE:krkr2>
            --output-dir ${CMAKE_BINARY_DIR}/sd-transition)
    set_tests_properties(sd-transition-runtime PROPERTIES TIMEOUT 300 LABELS "integration;visual")
    # 通用转场（UnivTransBlend/_a/_d）：只由 tTVPUniversalTransHandler 派发
    # （转场名 "universal"，需要 rule 图像 + vague），sd-transition 的 crossfade
    # 不覆盖它。相位只能靠 RPC 逐帧 update() 推进；驱动同时核对 frame 与
    # window 两组像素、[gpu] 接管 与 [gpu-fallback] summary（KRKR2_GPU_STATS=1）。
    # 不加 --require-gpu：CPU-only CI 上 hardware 侧会回退软件，像素判据仍有效；
    # 有 GPU 的机器另外要求三条接管行齐全（judge 里按 tier=gpu 检查）。
    add_test(NAME universal-transition-runtime
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/smoke/repros/universal_transition_probe.py
            --engine $<TARGET_FILE:krkr2>
            --output-dir ${CMAKE_BINARY_DIR}/universal-transition)
    # Windows 托管 runner 的软件 Vulkan（lavapipe）下每帧比 Linux 慢一个量级，
    # frame/window 各跑两轮，每轮 100 帧 × 6 个转场图层，保留慢机超时余量。
    set_tests_properties(universal-transition-runtime PROPERTIES TIMEOUT 900 LABELS "integration;visual")

    # extrans / extNagano 转场（krkrsdl3 @c774f5e 移植）：脚本层 Plugins.link 两个
    # 模块后，beginTransition 必须能按名字解析全部 19 个 provider，并且每条带都
    # 真正写入像素（provider 的 Process() 跑过）。
    add_test(NAME extrans-trans-runtime
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/smoke/repros/extrans_trans_repro.py
            --engine $<TARGET_FILE:krkr2>
            --output-dir ${CMAKE_BINARY_DIR}/extrans-trans)
    set_tests_properties(extrans-trans-runtime PROPERTIES TIMEOUT 120 LABELS "integration;plugin;trans")
    # 视频叠加层：截帧钩子带 overlay（KRKR2_CAPTURE_OVERLAY=1）+ 不依赖 Timer 的
    # 夹具；断言视频矩形左右半色与两后端像素差，证明 overlay 真的被画出来。
    add_test(NAME video-overlay-runtime
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/smoke/repros/video_overlay_repro.py
            --engine $<TARGET_FILE:krkr2>
            --output-dir ${CMAKE_BINARY_DIR}/video-overlay)
    # 内部对两路各等 120s（窗口截帧在慢机上确实可能慢），ctest 预算给到
    # 两路之和 + 余量，否则会先被 ctest 杀掉而报 Timeout。
    set_tests_properties(video-overlay-runtime PROPERTIES TIMEOUT 300 LABELS "integration;visual")

    # 超分与 overlay 视频补帧：等尺寸 SR 零影响、放大输出确定性、blend/flow
    # 中间帧与硬切回退；同时检查 render-metrics 的 SR/FI 计数。
    add_test(NAME render-postprocess-runtime
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/smoke/repros/render_postprocess_repro.py
            --engine $<TARGET_FILE:krkr2>
            --output-dir ${CMAKE_BINARY_DIR}/render-postprocess)
    set_tests_properties(render-postprocess-runtime PROPERTIES TIMEOUT 300 LABELS "integration;visual")

    # alpha 图层（消息层形态）的文字路径：合成帧里裁剪行/参考行逐列比对。
    add_test(NAME text-clip-alpha-runtime
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/smoke/repros/text_clip_alpha_repro.py
            --engine $<TARGET_FILE:krkr2>
            --output-dir ${CMAKE_BINARY_DIR}/text-clip-alpha)
    set_tests_properties(text-clip-alpha-runtime PROPERTIES TIMEOUT 120 LABELS "integration;visual")
endif()

krkr2_add_catch2_tests(preload_budget_tests
    SOURCES preload_budget_test.cpp image_load_policy_test.cpp
    INCLUDES ${CMAKE_SOURCE_DIR}/cpp/core/visual/loader)
