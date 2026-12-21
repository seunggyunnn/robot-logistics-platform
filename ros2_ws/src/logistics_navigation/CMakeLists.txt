cmake_minimum_required(VERSION 3.16)
project(logistics_navigation)

find_package(ament_cmake REQUIRED)

install(DIRECTORY config launch DESTINATION share/${PROJECT_NAME}
        PATTERN ".gitkeep" EXCLUDE)

ament_package()
