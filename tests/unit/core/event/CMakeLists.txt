find_package(Threads REQUIRED)

# Compile the backend-independent hook source without the legacy event host.
krkr2_add_catch2_tests(frame_hook_tests
    SOURCES post_update_test.cpp post_update_registration.cpp
        ${CMAKE_SOURCE_DIR}/cpp/core/event/PostUpdateEvent.cpp
        ${CMAKE_SOURCE_DIR}/cpp/core/event/FrameStep.cpp
    INCLUDES ${CMAKE_SOURCE_DIR}/cpp/core/event)

krkr2_add_catch2_tests(main_thread_message_tests
    SOURCES main_thread_message_queue_test.cpp
        ${CMAKE_SOURCE_DIR}/cpp/core/event/MainThreadMessageQueue.cpp
        ${CMAKE_SOURCE_DIR}/cpp/core/event/impl/NativeEventQueue.cpp
    INCLUDES ${CMAKE_SOURCE_DIR}/cpp/core/event ${CMAKE_SOURCE_DIR}/cpp/core/event/impl
    LIBRARIES Threads::Threads)
