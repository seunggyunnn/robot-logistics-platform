cmake_minimum_required(VERSION 3.16)
project(logistics_task_manager)

find_package(ament_cmake REQUIRED)
find_package(rclcpp REQUIRED)
find_package(rclcpp_action REQUIRED)
find_package(geometry_msgs REQUIRED)
find_package(nav2_msgs REQUIRED)
find_package(logistics_interfaces REQUIRED)
find_package(nlohmann_json REQUIRED)
find_package(Boost REQUIRED)
find_package(Threads REQUIRED)

# Warning set for first-party code. Boost and nlohmann headers come from system include paths,
# so their internals do not trigger these diagnostics.
set(LTM_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor -Wconversion
    -Wsign-conversion)

add_library(logistics_task_manager_core
    src/task_fsm.cpp
    src/websocket_client.cpp
)
target_compile_features(logistics_task_manager_core PUBLIC cxx_std_20)
set_target_properties(logistics_task_manager_core PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(logistics_task_manager_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_compile_options(logistics_task_manager_core PRIVATE ${LTM_WARNINGS})
target_link_libraries(logistics_task_manager_core PUBLIC
    nlohmann_json::nlohmann_json
    Boost::headers
    Threads::Threads
)

add_executable(task_manager
    src/main.cpp
    src/task_manager.cpp
)
# cxx_std_20 and CXX_EXTENSIONS OFF propagate from logistics_task_manager_core (PUBLIC).
target_compile_options(task_manager PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
target_link_libraries(task_manager
    logistics_task_manager_core
)
ament_target_dependencies(task_manager
    rclcpp
    rclcpp_action
    geometry_msgs
    nav2_msgs
    logistics_interfaces
)

install(TARGETS task_manager DESTINATION lib/${PROJECT_NAME})

install(DIRECTORY config launch DESTINATION share/${PROJECT_NAME}
        PATTERN ".gitkeep" EXCLUDE)

if(BUILD_TESTING)
    find_package(ament_cmake_gtest REQUIRED)

    ament_add_gtest(test_task_fsm test/test_task_fsm.cpp)
    if(TARGET test_task_fsm)
        target_compile_options(test_task_fsm PRIVATE -Wall -Wextra -Wpedantic)
        target_link_libraries(test_task_fsm logistics_task_manager_core)
    endif()

    ament_add_gtest(test_websocket_client test/test_websocket_client.cpp)
    if(TARGET test_websocket_client)
        target_compile_options(test_websocket_client PRIVATE -Wall -Wextra -Wpedantic)
        target_link_libraries(test_websocket_client logistics_task_manager_core)
    endif()
endif()

ament_package()
