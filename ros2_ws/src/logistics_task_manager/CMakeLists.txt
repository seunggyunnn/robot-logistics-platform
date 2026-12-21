cmake_minimum_required(VERSION 3.16)
project(logistics_task_manager)

find_package(ament_cmake REQUIRED)

find_package(rclcpp REQUIRED)
find_package(rclcpp_action REQUIRED)
find_package(logistics_interfaces REQUIRED)

add_executable(task_manager src/main.cpp src/task_manager.cpp src/websocket_client.cpp)
target_compile_features(task_manager PRIVATE cxx_std_20)
set_target_properties(task_manager PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(task_manager PRIVATE include)
ament_target_dependencies(task_manager rclcpp rclcpp_action logistics_interfaces)
install(TARGETS task_manager DESTINATION lib/${PROJECT_NAME})

install(DIRECTORY config launch DESTINATION share/${PROJECT_NAME}
        PATTERN ".gitkeep" EXCLUDE)

ament_package()
