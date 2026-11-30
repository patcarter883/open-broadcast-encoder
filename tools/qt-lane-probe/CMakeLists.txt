cmake_minimum_required(VERSION 3.21)
project(qt_lane_probe LANGUAGES CXX)

# Not part of the product build. This exists so a CI runner can prove the Qt lane (build, run, deploy
# size) before the UI migration depends on it. Nothing in source/ links it.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

add_executable(qt-lane-probe main.cpp)
target_link_libraries(qt-lane-probe PRIVATE Qt6::Widgets)
