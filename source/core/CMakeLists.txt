# The status document: plain data for the UI and the HTTP API, JSON only here.
cmake_minimum_required(VERSION 3.28)

project(
    status-lib
    LANGUAGES CXX
)

# ---- Declare library ----

add_library(status_lib STATIC)

target_sources(status_lib ${warning_guard}
  PUBLIC
    status.h
    status.cpp
)

target_include_directories(status_lib PUBLIC
    ${CMAKE_SOURCE_DIR}/source
)

target_compile_features(status_lib PUBLIC cxx_std_20)

# PUBLIC, not PRIVATE: target_sources exposes status.cpp, so every consumer --
# the test, later the API and the app -- recompiles it and needs nlohmann's
# include path. See source/control/CMakeLists.txt for the same rule.
target_link_libraries(status_lib PUBLIC
    nlohmann_json::nlohmann_json
)
