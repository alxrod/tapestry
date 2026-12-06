# The stereo viewer spike: its own project, built on its own (not part of the plugin's build).
#   cmake -S spikes/stereo-viewer -B spikes/stereo-viewer/build && cmake --build spikes/stereo-viewer/build
# Needs SDL3 and GLES 3 (Arch: sdl3, libglvnd/mesa). The pure tests build without either:
#   cmake -S spikes/stereo-viewer -B build-viewer-tests -DSTEREO_VIEWER_TESTS_ONLY=ON
cmake_minimum_required(VERSION 3.20)
project(tapestry_stereo_viewer LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
option(STEREO_VIEWER_TESTS_ONLY "Only the pure tests (no SDL3 or GLES needed)" OFF)

find_package(Threads REQUIRED)
set(warnings -Wall -Wextra)

add_library(stereo_imu STATIC src/imu.c)
target_include_directories(stereo_imu PUBLIC src)
target_link_libraries(stereo_imu PUBLIC Threads::Threads m)
target_compile_options(stereo_imu PRIVATE ${warnings})

add_library(stereo_model STATIC src/model.cpp)
target_include_directories(stereo_model PUBLIC src)
# Vendored single-header libraries: their own warnings are theirs.
target_include_directories(stereo_model SYSTEM PUBLIC vendor)
target_compile_options(stereo_model PRIVATE ${warnings})

enable_testing()
add_executable(imu_test tests/imu_test.c)
target_link_libraries(imu_test PRIVATE stereo_imu)
target_compile_options(imu_test PRIVATE ${warnings})
add_test(NAME imu COMMAND imu_test)

add_executable(stereo_test tests/stereo_test.cpp)
target_link_libraries(stereo_test PRIVATE stereo_model)
target_compile_options(stereo_test PRIVATE ${warnings})
add_test(NAME stereo COMMAND stereo_test "${CMAKE_CURRENT_SOURCE_DIR}/models")

if(NOT STEREO_VIEWER_TESTS_ONLY)
  find_package(SDL3 REQUIRED CONFIG)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(GLES REQUIRED IMPORTED_TARGET glesv2)
  add_executable(stereo-viewer src/main.cpp)
  target_include_directories(stereo-viewer SYSTEM PRIVATE vendor)
  target_link_libraries(stereo-viewer PRIVATE stereo_imu stereo_model SDL3::SDL3 PkgConfig::GLES)
  target_compile_options(stereo-viewer PRIVATE ${warnings})
endif()
