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
    status_collect.h
    status_collect.cpp
)

target_include_directories(status_lib PUBLIC
    ${CMAKE_SOURCE_DIR}/source
)

target_compile_features(status_lib PUBLIC cxx_std_20)

# PUBLIC, not PRIVATE: target_sources lists status.cpp PUBLIC (the tree's
# convention -- see source/control/CMakeLists.txt), so every consumer recompiles
# that translation unit and needs nlohmann's include path itself.
target_link_libraries(status_lib PUBLIC
    nlohmann_json::nlohmann_json
)

add_library(commands_lib STATIC)

target_sources(commands_lib ${warning_guard}
  PUBLIC
    commands.h
    commands.cpp
    api.h
    api.cpp
)

target_include_directories(commands_lib PUBLIC
    ${CMAKE_SOURCE_DIR}/source
    ${CMAKE_SOURCE_DIR}/external
)

target_compile_features(commands_lib PUBLIC cxx_std_20)

# PUBLIC for the reason in source/control/CMakeLists.txt: consumers recompile
# api.cpp and inherit the TLS define and the OpenSSL link from here.
target_link_libraries(commands_lib PUBLIC
    nlohmann_json::nlohmann_json
    httplib_ssl
    Threads::Threads
    status_lib
)
