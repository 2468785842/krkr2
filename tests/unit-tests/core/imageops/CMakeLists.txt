krkr2_add_catch2_tests(image_ops_tests
    SOURCES image_ops_test.cpp
    LIBRARIES core_imageops
    INCLUDES ${KRKR2_TESTS_DIR}/tools/imageops)

# Validation tools only. OpenCV never enters the runtime or default test closure.
option(KRKR2_IMAGEOPS_OPENCV_REFERENCE "Build optional live OpenCV comparison and fixture generator" OFF)
option(KRKR2_BUILD_IMAGEOPS_BENCHMARK "Build the direct-OpenCV/ImageOps comparison" OFF)
if(KRKR2_IMAGEOPS_OPENCV_REFERENCE OR KRKR2_BUILD_IMAGEOPS_BENCHMARK)
    find_package(OpenCV 4.7 REQUIRED COMPONENTS core imgproc)
    if(NOT OpenCV_VERSION VERSION_EQUAL "4.7.0")
        message(FATAL_ERROR "ImageOps reference requires OpenCV 4.7.0")
    endif()
endif()

if(KRKR2_IMAGEOPS_OPENCV_REFERENCE)
    krkr2_add_catch2_tests(image_ops_reference_tests
        SOURCES image_ops_reference_test.cpp
        LIBRARIES core_imageops opencv_core opencv_imgproc
        INCLUDES ${OpenCV_INCLUDE_DIRS} ${KRKR2_TESTS_DIR}/tools/imageops
        TEST_PREFIX "reference: ")

    add_executable(image_ops_generate_golden ${KRKR2_TESTS_DIR}/tools/imageops/generate_golden.cpp)
    target_include_directories(image_ops_generate_golden PRIVATE
        ${OpenCV_INCLUDE_DIRS} ${PROJECT_SOURCE_DIR}/cpp/core)
    target_link_libraries(image_ops_generate_golden PRIVATE opencv_core opencv_imgproc)
endif()

if(KRKR2_BUILD_IMAGEOPS_BENCHMARK)
    add_executable(image_ops_benchmark ${KRKR2_TESTS_DIR}/tools/imageops/benchmark.cpp)
    target_include_directories(image_ops_benchmark PRIVATE ${OpenCV_INCLUDE_DIRS})
    target_link_libraries(image_ops_benchmark PRIVATE core_imageops opencv_core opencv_imgproc)
endif()
