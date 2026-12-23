# UTF-8 路径 helper 是纯头文件，用例只验证其平台行为。
krkr2_add_catch2_tests(utf8_file_tests
    SOURCES utf8_file_test.cpp
    INCLUDES ${CMAKE_SOURCE_DIR}/cpp/core/utils)

krkr2_add_catch2_tests(timer_wheel_tests ENGINE_MAIN
    SOURCES timer_wheel_test.cpp
    LIBRARIES krkr2core
    INCLUDES ${CMAKE_SOURCE_DIR}/cpp/core/utils
             ${CMAKE_SOURCE_DIR}/cpp/core/utils/impl)

krkr2_add_catch2_tests(random_determinism_tests ENGINE_MAIN
    SOURCES random_determinism_test.cpp
    LIBRARIES krkr2core
    INCLUDES ${CMAKE_SOURCE_DIR}/cpp/core/utils
             ${CMAKE_SOURCE_DIR}/cpp/core/utils/impl)

krkr2_add_catch2_tests(thread_task_tests ENGINE_MAIN
    SOURCES thread_task_test.cpp
    LIBRARIES krkr2core
    INCLUDES ${CMAKE_SOURCE_DIR}/cpp/core/utils
             ${CMAKE_SOURCE_DIR}/cpp/core/utils/impl)
