cmake_minimum_required(VERSION 3.16)
project(logistics_interfaces)

find_package(ament_cmake REQUIRED)

find_package(rosidl_default_generators REQUIRED)
# Register the approved .msg and .action files here in stage 4.
ament_export_dependencies(rosidl_default_runtime)

ament_package()
