install(
    TARGETS open-broadcast-encoder_exe
    RUNTIME COMPONENT Runtime
)

if(PROJECT_IS_TOP_LEVEL)
  # ---- CPack configuration ----
  set(CPACK_PACKAGE_NAME "Open Broadcast Encoder")
  set(CPACK_PACKAGE_VENDOR "Open Broadcast")
  set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Streaming Broadcast Video Encoder")
  set(CPACK_PACKAGE_VERSION_MAJOR ${PROJECT_VERSION_MAJOR})
  set(CPACK_PACKAGE_VERSION_MINOR ${PROJECT_VERSION_MINOR})
  set(CPACK_PACKAGE_VERSION_PATCH ${PROJECT_VERSION_PATCH})
  set(CPACK_PACKAGE_INSTALL_DIRECTORY "Open Broadcast Encoder")
  set(CPACK_COMPONENTS_ALL Runtime)

  if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    # ---- Windows NSIS installer ----
    set(CPACK_GENERATOR "NSIS")
    set(CPACK_NSIS_PACKAGE_NAME "Open Broadcast Encoder ${PROJECT_VERSION}")
    set(CPACK_NSIS_DISPLAY_NAME "Open Broadcast Encoder")
    set(CPACK_NSIS_INSTALL_ROOT "$PROGRAMFILES64")
    set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
    set(CPACK_NSIS_MUI_FINISHPAGE_RUN "open-broadcast-encoder.exe")
    set(CPACK_NSIS_CREATE_ICONS_EXTRA
      "CreateShortcut '$SMPROGRAMS\\\\$STARTMENU_FOLDER\\\\Open Broadcast Encoder.lnk' '$INSTDIR\\\\bin\\\\open-broadcast-encoder.exe'"
    )
    set(CPACK_NSIS_DELETE_ICONS_EXTRA
      "Delete '$SMPROGRAMS\\\\$STARTMENU_FOLDER\\\\Open Broadcast Encoder.lnk'"
    )

    # ---- Bundle MinGW runtime DLLs ----
    # Under MSYS2 these also arrive through the GStreamer bin glob above (every ${_gst_prefix}/bin/*.dll
    # is copied), but that makes the C++ runtime an accident of the GStreamer prefix. Name them, and
    # search the environment the build actually runs in: MSYSTEM_PREFIX is /ucrt64 or /mingw64 under
    # MSYS2, while a Linux cross build keeps them in the cross toolchain's sysroot.
    foreach(_mingw_dll libgcc_s_seh-1.dll libstdc++-6.dll libwinpthread-1.dll libssp-0.dll)
      find_file(_found_dll "${_mingw_dll}"
        PATHS /usr/x86_64-w64-mingw32/bin
        $ENV{MSYSTEM_PREFIX}/bin
        PATH_SUFFIXES . 14 13 12
        NO_DEFAULT_PATH
      )
      if(_found_dll)
        install(FILES "${_found_dll}" DESTINATION bin COMPONENT Runtime)
      endif()
      unset(_found_dll CACHE)
    endforeach()

    # ---- Self-contained GStreamer ----
    # A customer machine has no GStreamer, so the runtime DLLs ship beside the
    # executable (Windows resolves them from there) and the plugins go to
    # lib/gstreamer-1.0, which main() points GST_PLUGIN_PATH_1_0 at. The plugin
    # set is the one the element inventory names -- see the packaging plan.
    if(DEFINED ENV{GSTREAMER_MINGW_PREFIX})
      set(_gst_prefix "$ENV{GSTREAMER_MINGW_PREFIX}")
      install(DIRECTORY "${_gst_prefix}/bin/"
        DESTINATION bin COMPONENT Runtime
        FILES_MATCHING PATTERN "*.dll"
      )
      install(DIRECTORY "${_gst_prefix}/lib/gstreamer-1.0/"
        DESTINATION lib/gstreamer-1.0 COMPONENT Runtime
        FILES_MATCHING PATTERN "*.dll"
      )
    else()
      message(WARNING
        "GSTREAMER_MINGW_PREFIX is not set: the installer will not carry "
        "GStreamer and will fail on a machine that has none.")
    endif()

    # ---- Qt runtime ----
    # Same reasoning as the GStreamer glob: a customer machine has no Qt, and
    # Windows resolves DLLs from the exe's own directory. Qt finds its platform
    # plugin at <exe>/platforms, which is why qwindows.dll keeps that shape.
    if(DEFINED ENV{MSYSTEM_PREFIX})
      set(_qt_prefix "$ENV{MSYSTEM_PREFIX}")
      install(DIRECTORY "${_qt_prefix}/bin/"
        DESTINATION bin COMPONENT Runtime
        FILES_MATCHING PATTERN "Qt6*.dll"
      )
      install(DIRECTORY "${_qt_prefix}/share/qt6/plugins/platforms/"
        DESTINATION bin/platforms COMPONENT Runtime
        FILES_MATCHING PATTERN "qwindows.dll"
      )
    endif()

  else()
    set(CPACK_GENERATOR "TGZ")
  endif()

  include(CPack)
endif()
