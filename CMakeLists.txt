cmake_minimum_required(VERSION 3.16)
project(B18CourseRegistration VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt5 5.12 REQUIRED COMPONENTS Widgets)
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)
if(NOT CMAKE_USE_PTHREADS_INIT)
    message(FATAL_ERROR "B18 requires POSIX threads")
endif()

add_library(b18_ipc common/ipc/message.cpp)
target_include_directories(b18_ipc PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/common")

add_executable(b18_portal app/main.cpp)
target_link_libraries(b18_portal PRIVATE Qt5::Widgets)

include(CTest)
if(BUILD_TESTING)
    add_executable(b18_ipc_test tests/ipc_message_test.cpp)
    target_link_libraries(b18_ipc_test PRIVATE b18_ipc)
    add_test(NAME ipc_message COMMAND b18_ipc_test)

    add_test(NAME qt_window_smoke COMMAND b18_portal --smoke-test)
    set_tests_properties(qt_window_smoke PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 10
    )
endif()
