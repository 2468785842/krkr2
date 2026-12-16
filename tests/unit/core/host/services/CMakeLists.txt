krkr2_add_catch2_tests(writable_storage_tests
    SOURCES writable_storage_test.cpp
    LIBRARIES core_host_services
    INCLUDES "${KRKR2CORE_PATH}/host/services")

krkr2_add_catch2_tests(host_services_tests
    SOURCES host_services_test.cpp
    LIBRARIES core_host_services core_host_assets
    INCLUDES "${KRKR2CORE_PATH}/host/services")
