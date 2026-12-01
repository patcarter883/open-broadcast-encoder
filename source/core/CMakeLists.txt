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
    status_panes.h
    status_panes.cpp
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

# PRIVATE: the archive is compiled once and linked, never recompiled into a consumer.
target_sources(commands_lib ${warning_guard}
  PRIVATE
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

# PUBLIC link, not PUBLIC sources: the objects here still compile against the
# TLS define and the OpenSSL link, and consumers inherit both.
target_link_libraries(commands_lib PUBLIC
    nlohmann_json::nlohmann_json
    httplib_ssl
    Threads::Threads
    status_lib
)

# The session's config surface, pinned without a pipeline or a thread.
add_library(session_lib STATIC)
target_sources(session_lib ${warning_guard}
  PRIVATE
    session.h
    session_host.h
    session_probe.h
    session.cpp
    config_patch_json.h
    config_patch_json.cpp
)
target_include_directories(session_lib PUBLIC
    ${CMAKE_SOURCE_DIR}/source
)
target_compile_features(session_lib PUBLIC cxx_std_20)
# PUBLIC link for the reason above: config_patch_json.cpp needs nlohmann and
# session.cpp needs the core types, and consumers need the same include paths.
target_link_libraries(session_lib PUBLIC
    open-broadcast-encoder_lib
    commands_lib
    nlohmann_json::nlohmann_json
)
