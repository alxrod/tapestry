cmake_minimum_required(VERSION 3.20)
project(omarchy_canvas LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

include(CTest)

option(OMARCHY_CANVAS_BUILD_PLUGIN "Build the Hyprland plugin shared library (Linux only; Hyprland 0.56 or >=0.57)" OFF)
set(OMARCHY_CANVAS_HYPRLAND_BUILD_ID "" CACHE STRING "Compiled-in /usr/bin/Hyprland ELF GNU Build ID")

add_subdirectory(canvas-core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
  # canvas-core is linked into the plugin: no unique symbols from it either, or glibc keeps the
  # plugin loaded after dlclose() (an unoptimized build keeps a few of its inline constants).
  target_compile_options(omarchy_canvas_core PRIVATE -fno-gnu-unique)
endif()

if(BUILD_TESTING)
  add_executable(omarchy_canvas_plugin_core_tests tests/plugin_core_tests.cc)
  target_include_directories(omarchy_canvas_plugin_core_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(omarchy_canvas_plugin_core_tests PRIVATE omarchy_canvas_core)
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(omarchy_canvas_plugin_core_tests PRIVATE
      -Wall -Wextra -Wpedantic -Werror -ffp-contract=off)
  endif()
  add_test(NAME omarchy_canvas_plugin_core_contract COMMAND omarchy_canvas_plugin_core_tests)

  # The XREAL ultrawide one-shot, against fake glasses and a fake sysfs.
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_test(NAME omarchy_canvas_xreal_ultrawide
      COMMAND "${Python3_EXECUTABLE}" -B -I "${CMAKE_CURRENT_SOURCE_DIR}/tests/xreal_ultrawide_test.py")
    add_test(NAME omarchy_canvas_xreal_wear
      COMMAND "${Python3_EXECUTABLE}" -B -I "${CMAKE_CURRENT_SOURCE_DIR}/tests/xreal_wear_test.py")
    # The feedback reporter's helper, against a loopback mock of its server.
    add_test(NAME tapestry_feedback
      COMMAND "${Python3_EXECUTABLE}" -B -I "${CMAKE_CURRENT_SOURCE_DIR}/tests/tapestry_feedback_test.py")
  endif()
endif()

if(OMARCHY_CANVAS_BUILD_PLUGIN)
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "OMARCHY_CANVAS_BUILD_PLUGIN requires Linux with Hyprland >=0.56 headers")
  endif()

  find_package(PkgConfig REQUIRED)
  pkg_check_modules(HYPRLAND REQUIRED IMPORTED_TARGET hyprland>=0.56.0)
  string(REGEX MATCH "^0\\.([0-9]+)" _hl_minor "${HYPRLAND_VERSION}")
  set(OMARCHY_CANVAS_HYPRLAND_MINOR "${CMAKE_MATCH_1}")
  # One source tree for both: 0.56 is Omarchy's stable channel, 0.57 its rc and edge channels.
  # hypr_compat.hpp picks each API's shape by this minor.
  if(NOT OMARCHY_CANVAS_HYPRLAND_MINOR OR OMARCHY_CANVAS_HYPRLAND_MINOR LESS 56)
    message(FATAL_ERROR "tapestry needs Hyprland 0.56 or newer (found '${HYPRLAND_VERSION}')")
  endif()
  message(STATUS "Hyprland ${HYPRLAND_VERSION}: OMARCHY_CANVAS_HYPRLAND_MINOR=${OMARCHY_CANVAS_HYPRLAND_MINOR}")
  pkg_check_modules(CAIRO REQUIRED IMPORTED_TARGET cairo)  # dotted-ground tile
  pkg_check_modules(PIXMAN REQUIRED IMPORTED_TARGET pixman-1)

  if(OMARCHY_CANVAS_HYPRLAND_BUILD_ID STREQUAL "")
    find_program(HYPRLAND_BIN Hyprland)
    find_program(READELF_BIN readelf)
    if(HYPRLAND_BIN AND READELF_BIN)
      execute_process(
        COMMAND "${READELF_BIN}" -n "${HYPRLAND_BIN}"
        OUTPUT_VARIABLE _readelf_out
        RESULT_VARIABLE _readelf_rc
      )
      if(_readelf_rc EQUAL 0 AND _readelf_out MATCHES "Build ID: ([0-9a-f]+)")
        set(OMARCHY_CANVAS_HYPRLAND_BUILD_ID "${CMAKE_MATCH_1}")
      endif()
    endif()
  endif()

  add_library(omarchy-canvas SHARED
    src/runtime.cpp
    src/session.cpp
    src/agent_dialogs.cpp
    src/dispatch.cpp
    src/input.cpp
    src/render_native.cpp
    src/render_chrome.cpp
    src/xreal.cpp
    src/canvas_algorithm.cpp
    src/glasses_row.cpp
    src/glasses_island.cpp
    src/canvas_rounding.cpp
    src/aspect_lock.cpp
    src/load_log.cpp
    src/glasses_time.cpp
    src/agent_claims.cpp
    src/focus_borrow.cpp
    src/agent_cards.cpp
  )
  set_target_properties(omarchy-canvas PROPERTIES
    PREFIX ""
    OUTPUT_NAME "omarchy-tapestry"
    CXX_STANDARD 26
    CXX_STANDARD_REQUIRED ON
  )
  target_include_directories(omarchy-canvas PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  if(OMARCHY_CANVAS_HYPRLAND_MINOR LESS 57)
    # Hyprland 0.56 (Omarchy stable): headers at the paths 0.57 moved them to.
    target_include_directories(omarchy-canvas BEFORE PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/shim-hyprland-0.56")
  endif()
  target_link_libraries(omarchy-canvas PRIVATE
    omarchy_canvas_core
    PkgConfig::HYPRLAND
    PkgConfig::CAIRO
    PkgConfig::PIXMAN
  )
  # The version the plugin tells Hyprland (`hyprctl plugin list`), which `tapestry update` and
  # `tapestry status` compare with the installed package's to catch a session still running an
  # older plugin. Read from the PKGBUILD, the one place a release sets it, so the two can't drift.
  file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/packaging/PKGBUILD" _tapestry_pkgver REGEX "^pkgver=")
  string(REGEX REPLACE "^pkgver=" "" TAPESTRY_VERSION "${_tapestry_pkgver}")
  if(NOT TAPESTRY_VERSION MATCHES "^[0-9]+(\\.[0-9]+)+$")
    message(FATAL_ERROR "can't read pkgver from packaging/PKGBUILD (got '${TAPESTRY_VERSION}')")
  endif()
  message(STATUS "Tapestry ${TAPESTRY_VERSION}")
  target_compile_definitions(omarchy-canvas PRIVATE
    OMARCHY_CANVAS_VERSION="${TAPESTRY_VERSION}"
    OMARCHY_CANVAS_HYPRLAND_BUILD_ID="${OMARCHY_CANVAS_HYPRLAND_BUILD_ID}"
    OMARCHY_CANVAS_HYPRLAND_MINOR=${OMARCHY_CANVAS_HYPRLAND_MINOR}
  )
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
    # Required so dlclose() unloads omarchy-tapestry.so cleanly on plugin disable/uninstall.
    target_compile_options(omarchy-canvas PRIVATE -fno-gnu-unique)
  endif()
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(omarchy-canvas PRIVATE
      -Wall -Wextra -Werror -Wno-unused-parameter -ffp-contract=off)
  endif()

  include(GNUInstallDirs)
  # Paths are fixed because tapestry.lua and the scripts refer to them:
  #   /usr/lib/omarchy-tapestry/omarchy-tapestry.so, /usr/lib/omarchy-tapestry/xreal-ultrawide,
  #   /usr/share/omarchy-tapestry/tapestry.lua, /usr/bin/*
  install(TARGETS omarchy-canvas
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}/omarchy-tapestry"
  )
  install(FILES lua/tapestry.lua config/tapestry-glasses.lua DESTINATION "${CMAKE_INSTALL_DATADIR}/omarchy-tapestry")
  install(FILES shell/notifications/manifest.json shell/notifications/Service.qml
          DESTINATION "${CMAKE_INSTALL_DATADIR}/omarchy-tapestry/notifications")
  install(FILES shell/dock/manifest.json shell/dock/Dock.qml
          DESTINATION "${CMAKE_INSTALL_DATADIR}/omarchy-tapestry/dock")
  install(FILES shell/island/manifest.json shell/island/Island.qml
          DESTINATION "${CMAKE_INSTALL_DATADIR}/omarchy-tapestry/island")
  install(FILES shell/glasses-time/manifest.json shell/glasses-time/GlassesTime.qml
          DESTINATION "${CMAKE_INSTALL_DATADIR}/omarchy-tapestry/glasses-time")
  install(FILES shell/glasses-time/i18n/en.json
          DESTINATION "${CMAKE_INSTALL_DATADIR}/omarchy-tapestry/glasses-time/i18n")
  install(FILES shell/omnibar/manifest.json shell/omnibar/MenuSwitch.qml shell/omnibar/Omnibar.qml
          shell/omnibar/BarWidget.qml shell/omnibar/glow-bridge.py
          DESTINATION "${CMAKE_INSTALL_DATADIR}/omarchy-tapestry/omnibar")
  install(FILES shell/omnibar/i18n/en.json DESTINATION "${CMAKE_INSTALL_DATADIR}/omarchy-tapestry/omnibar/i18n")
  # The feedback popup with its retry service and helper, and the bar's button for it.
  install(FILES shell/feedback/manifest.json shell/feedback/Panel.qml shell/feedback/Card.qml
          shell/feedback/Service.qml shell/feedback/tapestry-feedback.py
          DESTINATION "${CMAKE_INSTALL_DATADIR}/omarchy-tapestry/feedback")
  install(FILES shell/feedback/i18n/en.json DESTINATION "${CMAKE_INSTALL_DATADIR}/omarchy-tapestry/feedback/i18n")
  install(FILES shell/feedback-bar/manifest.json shell/feedback-bar/BarWidget.qml
          DESTINATION "${CMAKE_INSTALL_DATADIR}/omarchy-tapestry/feedback-bar")
  install(FILES shell/feedback-bar/i18n/en.json DESTINATION "${CMAKE_INSTALL_DATADIR}/omarchy-tapestry/feedback-bar/i18n")
  # The coding agents' skills (tapestry-agent: `tapestry agent`); `tapestry enable` links each into
  # their skills folders. A new skill goes here, in bin/tapestry's SKILLS and in
  # ci/linux-check-container.sh's package contents.
  set(TAPESTRY_SKILLS tapestry-agent tapestry-present)
  foreach(skill IN LISTS TAPESTRY_SKILLS)
    install(FILES agents/skills/${skill}/SKILL.md
            DESTINATION "${CMAKE_INSTALL_DATADIR}/omarchy-tapestry/skills/${skill}")
  endforeach()
  install(PROGRAMS bin/tapestry bin/tapestry-layout-toggle
    DESTINATION "${CMAKE_INSTALL_BINDIR}")
  # Started by the plugin when XREAL One-family glasses arrive in their regular mode.
  install(PROGRAMS libexec/xreal-ultrawide DESTINATION "${CMAKE_INSTALL_LIBDIR}/omarchy-tapestry")
  # Started by the plugin when XREAL One-family glasses arrive; tells it when they come off the head.
  install(PROGRAMS libexec/xreal-wear DESTINATION "${CMAKE_INSTALL_LIBDIR}/omarchy-tapestry")
  # Run by `tapestry agent option` and `arrange`: where an agent's option windows go in the Map.
  install(PROGRAMS libexec/tapestry-arrange DESTINATION "${CMAKE_INSTALL_LIBDIR}/omarchy-tapestry")
endif()
