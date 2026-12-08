cmake_minimum_required(VERSION 3.20)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(omarchy_canvas_core LANGUAGES CXX)
  set(CMAKE_CXX_STANDARD 20)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  include(CTest)
endif()
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(omarchy_canvas_core STATIC
  src/band_geometry.cc
  src/map_navigation.cc
  src/map_pointer.cc
  src/map_camera.cc
  src/map_collision.cc
  src/map_push.cc
  src/map_from_tiles.cc
  src/map_docking.cc
  src/map_groups.cc
  src/tile_geometry.cc
  src/tile_builder.cc
  src/tile_edits.cc
  src/layout_validation.cc
  src/surface_policy.cc
  src/preview_budget.cc
  src/presentation_ledger.cc
  src/native_placement.cc
  src/native_window_geometry.cc
  src/stack_interactions.cc
  src/motion_plan.cc
  src/motion_layer.cc
  src/engine_motion.cc
  src/canvas_engine.cc
  src/command_delivery.cc
  src/layout_projection.cc
  src/workspace_layout.cc
  src/scene_layout.cc
  src/focus_borrow.cc
)
set_target_properties(omarchy_canvas_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(omarchy_canvas_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(omarchy_canvas_core PUBLIC cxx_std_20)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(omarchy_canvas_core PRIVATE
    -Wall -Wextra -Wpedantic -Werror -fno-exceptions -fno-rtti -ffp-contract=off)
endif()

if(BUILD_TESTING)
  set(_core_tests
    canvas_layout_tests:tests/layout_tests.cc:canvas_layout_contract
    canvas_motion_tests:tests/motion_tests.cc:canvas_motion_contract
    canvas_membership_tests:tests/membership_tests.cc:canvas_membership_contract
    canvas_workspace_layout_tests:tests/workspace_layout_tests.cc:canvas_workspace_layout_contract
    canvas_preview_budget_tests:tests/preview_budget_tests.cc:canvas_preview_budget_contract
    canvas_presentation_ledger_tests:tests/presentation_ledger_tests.cc:canvas_presentation_ledger_contract
    canvas_native_placement_tests:tests/native_placement_tests.cc:canvas_native_placement_contract
    canvas_motion_layer_tests:tests/motion_layer_tests.cc:canvas_motion_layer_contract
    canvas_map_pointer_tests:tests/map_pointer_tests.cc:canvas_map_pointer_contract
    canvas_map_camera_tests:tests/map_camera_tests.cc:canvas_map_camera_contract
    canvas_map_resize_tests:tests/map_resize_tests.cc:canvas_map_resize_contract
    canvas_command_delivery_tests:tests/command_delivery_tests.cc:canvas_command_delivery_contract
    canvas_map_working_set_tests:tests/map_working_set_tests.cc:canvas_map_working_set_contract
    canvas_focus_borrow_tests:tests/focus_borrow_tests.cc:canvas_focus_borrow_contract
  )
  foreach(_entry ${_core_tests})
    string(REPLACE ":" ";" _parts "${_entry}")
    list(GET _parts 0 _target)
    list(GET _parts 1 _src)
    list(GET _parts 2 _name)
    add_executable(${_target} ${_src})
    target_link_libraries(${_target} PRIVATE omarchy_canvas_core)
    if(_target STREQUAL "canvas_map_working_set_tests" AND CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
      target_compile_options(${_target} PRIVATE -Wall -Wextra -Wpedantic -Werror -ffp-contract=off)
    endif()
    add_test(NAME ${_name} COMMAND ${_target})
  endforeach()
endif()
