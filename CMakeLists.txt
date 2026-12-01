cmake_minimum_required(VERSION 3.28)


include(cmake/prelude.cmake)

project(
    open-broadcast-encoder
    VERSION 1.0.1
    DESCRIPTION "Streaming Broadcast Video Encoder"
    HOMEPAGE_URL "https://stream.huntervalleyit.net.au/"
    LANGUAGES C CXX
)

# The product version, in one place: every target in this tree reads it through
# source/version.h, and the window title, --version and the release artefacts
# all name the same string.
add_compile_definitions(OBC_VERSION="${PROJECT_VERSION}")

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake/modules")
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_BUILD_PARALLEL_LEVEL 16)

include(cmake/variables.cmake)

# The front end: `fltk` is the shipped console and the default, `qt` is the
# migration target and links Qt6::Widgets instead of the FLTK external.
set(OB_UI "fltk" CACHE STRING "UI toolkit: fltk (default) or qt")

# An old cache entry held the option's OFF; read it as the default, not an error.
if(OB_UI STREQUAL "OFF" OR NOT OB_UI)
  set(OB_UI "fltk" CACHE STRING "UI toolkit: fltk (default) or qt" FORCE)
endif()

if(NOT OB_UI STREQUAL "fltk" AND NOT OB_UI STREQUAL "qt")
  message(FATAL_ERROR "OB_UI is '${OB_UI}': choose fltk or qt.")
endif()

include(cmake/ExternalBuilds.cmake)

# ---------------------------------------------------------------------------
# NDI support (OPT-IN, default OFF).
#
# The encoder ingests NDI sources through GStreamer's `ndisrc`/`ndisrcdemux`
# elements (source/ndi_input/, source/encode/encode.cpp). Those elements load
# the proprietary NDI runtime *dynamically at run time*; the encoder never
# includes or calls the NDI SDK from C++. The SDK find/link below used to be
# `REQUIRED`, which made a proprietary SDK a hard build dependency even though
# nothing in this tree consumes it -- CI, where no SDK is installed, therefore
# died at Configure. It is now off by default.
#
#   OFF (default) -- no SDK needed and nothing NDI is linked. The NDI *input*
#                    still works at run time wherever the GStreamer NDI plugin
#                    and the official NDI runtime are installed.
#   ON            -- resolve and link the NDI SDK. Point NDI_SDK_DIR at the SDK
#                    on Linux/Windows (see cmake/modules/FindNDI.cmake); macOS
#                    uses the standard install location. Only needed if code is
#                    added that calls the SDK directly.
# ---------------------------------------------------------------------------
option(OBC_ENABLE_NDI "Require and link the proprietary NDI SDK" OFF)

if(OBC_ENABLE_NDI)
  find_package(NDI REQUIRED)
else()
  set(NDI_LIBRARIES "")
  set(NDI_INCLUDE_DIRS "")
  set(NDI_LIBRARY_DIR "")
endif()
message(STATUS "NDI support: ${OBC_ENABLE_NDI}")

find_package(nlohmann_json 3.2 REQUIRED)

# cpp-httplib is vendored (external/httplib.h) and, without this define, it REFUSES
# an https URL outright -- the scheme check throws
# std::invalid_argument("'https' scheme is not supported."), and the SSL client is
# never created. Every production endpoint this app talks to is https: the
# backplane API and each relay node's control_url. TLS is therefore not optional.
# The macro changes httplib's client layout, so it must be defined for EVERY
# translation unit that includes httplib.h -- hence an INTERFACE target rather than
# a per-library definition that could drift.
find_package(OpenSSL REQUIRED)
add_library(httplib_ssl INTERFACE)
target_compile_definitions(httplib_ssl INTERFACE CPPHTTPLIB_OPENSSL_SUPPORT)
target_link_libraries(httplib_ssl INTERFACE OpenSSL::SSL OpenSSL::Crypto)

find_package(PkgConfig REQUIRED)
    pkg_search_module(gstreamer REQUIRED IMPORTED_TARGET gstreamer-1.0>=1.28)
    # GstNetClientClock lives in gst/net, i.e. libgstnet-1.0 -- the plain
    # gstreamer-1.0 package's link flags do NOT cover it, so the net-time
    # clock call in source/encode/encode.cpp fails to link without this.
    pkg_search_module(gstreamer-net REQUIRED IMPORTED_TARGET gstreamer-net-1.0>=1.28)
    pkg_search_module(gstreamer-sdp REQUIRED IMPORTED_TARGET gstreamer-sdp-1.0>=1.28)
    pkg_search_module(gstreamer-rtp REQUIRED IMPORTED_TARGET gstreamer-rtp-1.0>=1.28)
    pkg_search_module(gstreamer-app REQUIRED IMPORTED_TARGET gstreamer-app-1.0>=1.28)
    pkg_search_module(gstreamer-video REQUIRED IMPORTED_TARGET gstreamer-video-1.0>=1.28)

# cmake's FindPkgConfig doesn't always propagate -L dirs from the pkg-config
# wrapper into INTERFACE_LINK_DIRECTORIES when cross-compiling.  Add them
# explicitly so the MinGW linker can find the import libraries.
if(CMAKE_CROSSCOMPILING AND DEFINED ENV{GSTREAMER_MINGW_PREFIX})
  link_directories("$ENV{GSTREAMER_MINGW_PREFIX}/lib")
endif()
if(CMAKE_CROSSCOMPILING AND NDI_LIBRARY_DIR)
  link_directories("${NDI_LIBRARY_DIR}")
endif()

add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/source/lib)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/source/net)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/source/ui)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/source/ndi_input)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/source/transport)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/source/encode)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/source/stats)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/source/core)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/source/url)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/source/control)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/source/backplane)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/source/bridge)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/source/calibrate)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/source/settings)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/source/tools)

# ---- Declare executable ----

# The probe's adapters are built with the executable rather than into
# calibrate_lib: they drive the live RIST sender, and that library is
# deliberately free of libRIST and GStreamer.
add_executable(open-broadcast-encoder_exe
  ${CMAKE_CURRENT_LIST_DIR}/source/main.cpp
  ${CMAKE_CURRENT_LIST_DIR}/source/calibrate/rist_probe.cpp
  ${CMAKE_CURRENT_LIST_DIR}/source/calibrate/rist_probe.h
)
add_executable(open-broadcast-encoder::exe ALIAS open-broadcast-encoder_exe)

set_property(TARGET open-broadcast-encoder_exe PROPERTY OUTPUT_NAME open-broadcast-encoder)

# The front end chooses its own sources and its own toolkit: ui_lib carries the
# Fl_ console, the Qt lane carries source/ui-qt and Qt6::Widgets instead.
set(OB_UI_LIBS ui_lib)
if(OB_UI STREQUAL "qt")
  find_package(Qt6 REQUIRED COMPONENTS Widgets)
  set(OB_UI_QT_DIR ${CMAKE_CURRENT_LIST_DIR}/source/ui-qt)
  # One compiled copy of the window and its factory, linked by the executable and
  # by qt_ui_smoke: a second copy is how the smoke drifts from what ships.
  add_library(ui_qt_lib STATIC
    ${OB_UI_QT_DIR}/qt_user_interface.cpp
    ${OB_UI_QT_DIR}/qt_user_interface.h
    ${OB_UI_QT_DIR}/qt_ui_factory.cpp)
  target_compile_definitions(ui_qt_lib PRIVATE OB_UI_QT)
  target_compile_features(ui_qt_lib PUBLIC cxx_std_20)
  target_include_directories(ui_qt_lib PUBLIC ${CMAKE_CURRENT_LIST_DIR}/source)
  target_link_libraries(ui_qt_lib PUBLIC Qt6::Widgets
    PRIVATE
      open-broadcast-encoder_lib
      session_lib
      commands_lib
      status_lib
      nlohmann_json::nlohmann_json)
  # The theme is a resource of the window itself, so the app and the smoke carry
  # the same one; declaring it on the test left the product unstyled.
  qt_add_resources(ui_qt_lib "uiqt_theme"
    PREFIX "/"
    BASE ${OB_UI_QT_DIR}
    FILES ${OB_UI_QT_DIR}/theme.qss)
  set(OB_UI_LIBS ui_qt_lib)
else()
  target_sources(open-broadcast-encoder_exe PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/source/ui_factory.cpp)
endif()

# CachyOS compiles its crt files with znver4 ISA notes which propagate into
# any linked binary and cause the glibc loader to reject the binary on older
# CPUs — even when the code itself targets the x86-64 baseline. Strip the
# note so the binary runs on any x86-64 regardless of the build host's CRT.
if(UNIX AND NOT APPLE AND NOT CMAKE_CROSSCOMPILING)
  find_program(OBJCOPY_EXE NAMES objcopy llvm-objcopy)
  if(OBJCOPY_EXE)
    add_custom_command(TARGET open-broadcast-encoder_exe POST_BUILD
      COMMAND ${OBJCOPY_EXE} --remove-section=.note.gnu.property
              $<TARGET_FILE:open-broadcast-encoder_exe>
      COMMENT "Stripping x86 ISA-level note for cross-CPU portability"
    )
  endif()
endif()

target_compile_features(open-broadcast-encoder_exe PRIVATE cxx_std_20)

# Compile-time signal for code that uses the SDK directly. No translation unit
# in this tree includes the SDK today (the NDI input is GStreamer-only), so the
# macro currently guards nothing; it is defined only when the feature is opted
# in so any future direct-SDK code can be fenced with #ifdef OBC_ENABLE_NDI.
target_compile_definitions(open-broadcast-encoder_exe PRIVATE
  $<$<BOOL:${OBC_ENABLE_NDI}>:OBC_ENABLE_NDI>)

# Every front-end binary links this one list: qt_ui_smoke links the target, so it
# cannot end up with a different set of libraries from the executable.
add_library(app_link INTERFACE)
target_link_libraries(app_link INTERFACE
  open-broadcast-encoder_lib
  stats_lib
  ndi_input_lib
  ${OB_UI_LIBS}
  encode_lib
  transport_lib
  control_lib
  backplane_lib
  bridge_lib
  settings_lib
  calibrate_lib
  session_lib
  commands_lib
  status_lib
  # httplib's TLS code is reached from control/backplane/bridge; on Windows the
  # static archives carry no OpenSSL reference of their own, so the executable
  # has to name it or ld reports every SSL symbol as undefined.
  httplib_ssl
  ristnet
  nlohmann_json::nlohmann_json
  PkgConfig::gstreamer
  PkgConfig::gstreamer-net
  PkgConfig::gstreamer-sdp
  PkgConfig::gstreamer-rtp
  PkgConfig::gstreamer-app
  PkgConfig::gstreamer-video
  ${NDI_LIBRARIES})

target_link_libraries(open-broadcast-encoder_exe PRIVATE app_link)

if(WIN32)
  # OpenSSL's certificate-store loader calls the Win32 crypto API directly, so
  # the executable needs crypt32; GetAdaptersAddresses lives in iphlpapi. MinGW
  # pulls in neither implicitly.
  target_link_libraries(open-broadcast-encoder_exe PRIVATE crypt32 ws2_32 iphlpapi)
endif()


target_include_directories(open-broadcast-encoder_exe PUBLIC SYSTEM
${RIST_INSTALL_DIR}/include
${RIST_INSTALL_DIR}/include/rist-cpp
${GSTREAMER_INCLUDE_DIRS}
${NDI_INCLUDE_DIRS})

target_include_directories(open-broadcast-encoder_exe PUBLIC
${CMAKE_CURRENT_LIST_DIR}/source
${CMAKE_CURRENT_LIST_DIR}/source/lib
${CMAKE_CURRENT_LIST_DIR}/source/stats
${CMAKE_CURRENT_LIST_DIR}/source/encode
${CMAKE_CURRENT_LIST_DIR}/source/transport
${CMAKE_CURRENT_LIST_DIR}/source/ndi_input
${CMAKE_CURRENT_LIST_DIR}/source/ui
${CMAKE_CURRENT_LIST_DIR}/source/control
${CMAKE_CURRENT_LIST_DIR}/source/backplane
${CMAKE_CURRENT_LIST_DIR}/source/bridge
${CMAKE_CURRENT_LIST_DIR}/external)


# The Qt window with no display: built only for the Qt front end, and registered
# as a CTest there. It is the sole runtime evidence this build can produce.
if(OB_UI STREQUAL "qt")
  add_executable(qt_ui_smoke ${OB_UI_QT_DIR}/qt_ui_smoke.cpp)
  target_compile_definitions(qt_ui_smoke PRIVATE OB_UI_QT)
  target_compile_features(qt_ui_smoke PRIVATE cxx_std_20)
  target_include_directories(qt_ui_smoke PRIVATE ${CMAKE_CURRENT_LIST_DIR}/source)
  target_link_libraries(qt_ui_smoke PRIVATE app_link)
endif()



# ---- Install rules ----

if(NOT CMAKE_SKIP_INSTALL_RULES)
  include(cmake/install-rules.cmake)
endif()

# ---- Developer mode ----

if(NOT open-broadcast-encoder_DEVELOPER_MODE)
  return()
elseif(NOT PROJECT_IS_TOP_LEVEL)
  message(
      AUTHOR_WARNING
      "Developer mode is intended for developers of open-broadcast-encoder"
  )
endif()

include(cmake/dev-mode.cmake)