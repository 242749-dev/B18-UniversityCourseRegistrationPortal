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

add_library(b18_portal_scheduling modules/student_portal/scheduling.cpp)
target_include_directories(b18_portal_scheduling PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/modules")
target_link_libraries(b18_portal_scheduling PUBLIC b18_ipc)

add_executable(b18_portal_worker modules/student_portal/worker.cpp)
target_link_libraries(b18_portal_worker PRIVATE b18_portal_scheduling Threads::Threads)

add_executable(b18_seat_worker modules/seat_allocator/worker.cpp)
target_link_libraries(b18_seat_worker PRIVATE b18_ipc Threads::Threads)

add_executable(b18_clash_worker modules/timetable_clash_checker/worker.cpp)
target_link_libraries(b18_clash_worker PRIVATE b18_ipc Threads::Threads)

add_library(b18_portal_ui
    app/clash_tab.cpp app/dashboard_style.cpp app/dashboard_assets.qrc app/portal_process.cpp app/portal_tab.cpp app/seat_tab.cpp
    app/allocation_metrics.cpp app/registration_surge.cpp app/registration_window.cpp
    app/validation_metrics.cpp app/worker_group.cpp)
set_target_properties(b18_portal_ui PROPERTIES AUTOMOC ON AUTORCC ON)
target_link_libraries(b18_portal_ui PUBLIC Qt5::Widgets b18_ipc PRIVATE b18_portal_scheduling Threads::Threads)

add_executable(b18_portal app/main.cpp)
target_link_libraries(b18_portal PRIVATE b18_portal_ui)
add_dependencies(b18_portal b18_portal_worker b18_seat_worker b18_clash_worker)

include(CTest)
if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)

    add_executable(b18_ipc_test tests/ipc_message_test.cpp)
    target_link_libraries(b18_ipc_test PRIVATE b18_ipc)
    add_test(NAME ipc_message COMMAND b18_ipc_test)

    add_test(NAME qt_window_smoke COMMAND b18_portal --smoke-test)
    set_tests_properties(qt_window_smoke PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 10
    )

    add_executable(b18_portal_scheduling_test tests/portal_scheduling_test.cpp)
    target_link_libraries(b18_portal_scheduling_test PRIVATE b18_portal_scheduling)
    add_test(NAME portal_scheduling COMMAND b18_portal_scheduling_test)

    add_executable(b18_portal_process_test tests/portal_process_test.cpp)
    target_include_directories(b18_portal_process_test PRIVATE app)
    target_link_libraries(b18_portal_process_test PRIVATE b18_portal_ui b18_portal_scheduling)
    add_dependencies(b18_portal_process_test b18_portal_worker)
    add_test(NAME portal_worker_reaping COMMAND b18_portal_process_test)
    set_tests_properties(portal_worker_reaping PROPERTIES TIMEOUT 10)

    add_executable(b18_portal_widget_test tests/portal_widget_test.cpp)
    target_include_directories(b18_portal_widget_test PRIVATE app)
    target_link_libraries(b18_portal_widget_test PRIVATE b18_portal_ui)
    add_dependencies(b18_portal_widget_test b18_portal_worker)
    add_test(NAME portal_widget COMMAND b18_portal_widget_test
        "${CMAKE_CURRENT_BINARY_DIR}/student-portal-performance.png")
    set_tests_properties(portal_widget PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 10)

    add_test(NAME portal_integration COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/portal_integration_test.py"
        "$<TARGET_FILE:b18_portal_worker>" "$<TARGET_FILE:b18_portal>")
    set_tests_properties(portal_integration PROPERTIES TIMEOUT 30)

    add_test(NAME seat_integration COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/seat_integration_test.py" "$<TARGET_FILE:b18_seat_worker>")
    set_tests_properties(seat_integration PROPERTIES TIMEOUT 30)

    add_executable(b18_seat_widget_test tests/seat_widget_test.cpp)
    target_include_directories(b18_seat_widget_test PRIVATE app)
    target_link_libraries(b18_seat_widget_test PRIVATE b18_portal_ui)
    add_dependencies(b18_seat_widget_test b18_portal_worker b18_seat_worker)
    add_test(NAME seat_widget COMMAND b18_seat_widget_test "${CMAKE_CURRENT_BINARY_DIR}/seat-performance.png")
    set_tests_properties(seat_widget PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 10)

    add_executable(b18_clash_test tests/clash_test.cpp)
    target_include_directories(b18_clash_test PRIVATE modules)
    target_link_libraries(b18_clash_test PRIVATE b18_ipc)
    add_test(NAME clash_timetable COMMAND b18_clash_test)

    add_test(NAME clash_integration COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/clash_integration_test.py" "$<TARGET_FILE:b18_clash_worker>")
    set_tests_properties(clash_integration PROPERTIES TIMEOUT 30)

    add_executable(b18_clash_widget_test tests/clash_widget_test.cpp)
    target_include_directories(b18_clash_widget_test PRIVATE app)
    target_link_libraries(b18_clash_widget_test PRIVATE b18_portal_ui)
    add_dependencies(b18_clash_widget_test b18_portal_worker b18_clash_worker b18_seat_worker)
    add_test(NAME clash_end_to_end COMMAND b18_clash_widget_test "${CMAKE_CURRENT_BINARY_DIR}/clash-performance.png")
    set_tests_properties(clash_end_to_end PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 12)

    add_executable(b18_registration_cancellation_test tests/registration_cancellation_test.cpp)
    target_include_directories(b18_registration_cancellation_test PRIVATE app)
    target_link_libraries(b18_registration_cancellation_test PRIVATE b18_portal_ui)
    add_dependencies(b18_registration_cancellation_test b18_portal_worker b18_clash_worker b18_seat_worker)
    add_test(NAME registration_cancellation COMMAND b18_registration_cancellation_test)
    set_tests_properties(registration_cancellation PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 15)

    add_test(NAME seat_cancellation COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/seat_cancellation_test.py" "$<TARGET_FILE:b18_seat_worker>")
    set_tests_properties(seat_cancellation PROPERTIES TIMEOUT 15)

    set(B18_WORKERS "$<TARGET_FILE:b18_portal_worker>" "$<TARGET_FILE:b18_clash_worker>"
        "$<TARGET_FILE:b18_seat_worker>")
    foreach(size IN ITEMS 100 500 1000)
        add_test(NAME system_integration_${size} COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/system_integration_test.py" ${size} ${B18_WORKERS})
        set_tests_properties(system_integration_${size} PROPERTIES TIMEOUT 110)
    endforeach()

    add_test(NAME worker_shutdown COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/worker_shutdown_test.py" ${B18_WORKERS})
    set_tests_properties(worker_shutdown PROPERTIES TIMEOUT 20)

    foreach(worker IN ITEMS portal seat clash)
        add_test(NAME ${worker}_signal_refresh COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/worker_signal_test.py"
            "${worker}" "$<TARGET_FILE:b18_${worker}_worker>")
        set_tests_properties(${worker}_signal_refresh PROPERTIES TIMEOUT 15)
    endforeach()

    add_executable(b18_registration_surge_test tests/registration_surge_test.cpp)
    target_include_directories(b18_registration_surge_test PRIVATE app modules)
    target_link_libraries(b18_registration_surge_test PRIVATE b18_portal_ui)
    add_dependencies(b18_registration_surge_test b18_portal_worker b18_clash_worker b18_seat_worker)
    foreach(scenario IN ITEMS 100 500 1000 close failure)
        add_test(NAME registration_surge_${scenario} COMMAND b18_registration_surge_test ${scenario})
        set_tests_properties(registration_surge_${scenario} PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 110)
    endforeach()

    foreach(size IN ITEMS 100 500 1000)
        foreach(mode IN ITEMS baseline paused)
            add_test(NAME allocation_metrics_${size}_${mode}
                COMMAND b18_registration_surge_test ${size} ${mode})
            set_tests_properties(allocation_metrics_${size}_${mode} PROPERTIES
                ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 110 RUN_SERIAL TRUE)
            add_test(NAME validation_metrics_${size}_${mode}
                COMMAND b18_registration_surge_test ${size} validation-${mode})
            set_tests_properties(validation_metrics_${size}_${mode} PROPERTIES
                ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 110 RUN_SERIAL TRUE)
        endforeach()
    endforeach()

    foreach(scenario IN ITEMS stale failure)
        add_test(NAME validation_metrics_${scenario} COMMAND b18_registration_surge_test validation-${scenario})
        set_tests_properties(validation_metrics_${scenario} PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 12)
    endforeach()

    add_test(NAME surge_integration COMMAND b18_registration_surge_test 100 integration-check)
    set_tests_properties(surge_integration PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30 RUN_SERIAL TRUE)

    add_test(NAME worker_group_ctrl_c COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/process_group_interrupt_test.py" "$<TARGET_FILE:b18_portal>")
    set_tests_properties(worker_group_ctrl_c PROPERTIES TIMEOUT 15)
endif()
