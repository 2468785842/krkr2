find_package(LibArchive REQUIRED)
krkr2_add_catch2_tests(log_format_tests
    SOURCES log_format_test.cpp file_log_test.cpp log_history_test.cpp
    LIBRARIES core_log LibArchive::LibArchive)
