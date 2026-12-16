# extrans / extNagano 的 provider 注册通过 ncbind 的 PreRegist 回调完成，需要
# 真正的 krkr2plugin（WHOLE_ARCHIVE）和引擎库；不启动完整应用。
krkr2_add_catch2_tests(trans_provider_registry_tests ENGINE_MAIN
    SOURCES trans_provider_registry_test.cpp
    LIBRARIES krkr2plugin krkr2core
    INCLUDES "${KRKR2CORE_PATH}/plugin" "${KRKR2CORE_PATH}/visual" "${KRKR2CORE_PATH}/visual/transition" "${TEST_CONFIG_DIR}")