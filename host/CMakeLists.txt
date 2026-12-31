# The gta6rt executable. Owned by the integrator. verify.sh s1 reads build/macos/gta6rt (x86_64 tree).
set(_gta6rt_host_sources src/main.cpp src/trace.cpp src/window_shim.cpp src/d3d12_trace_switch.cpp src/title_watch.cpp
  src/title_fixes.cpp src/title_graphics.cpp src/title_threads.cpp src/title_values.cpp)
list(APPEND _gta6rt_host_sources src/governor/governor.cpp src/governor/title_hooks.cpp src/governor/gpu_metal.mm)
if(GTA6RT_ARCH STREQUAL "x86_64")
  list(APPEND _gta6rt_host_sources src/trace_x86_64.S)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
  # No separate process on iOS: the engine is a static library inside the Pocket VI app. main() becomes gta6rt_host_main
  # and ios_entry.cpp provides gta6rt_host_ios_main, the app's door (ios/App/EngineBridge.h).
  add_library(gta6rt STATIC ${_gta6rt_host_sources} src/ios_entry.cpp src/ios_selftest.cpp)
  set_source_files_properties(src/main.cpp PROPERTIES COMPILE_DEFINITIONS "main=gta6rt_host_main")
else()
  add_executable(gta6rt ${_gta6rt_host_sources})
  set_target_properties(gta6rt PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()
target_compile_definitions(gta6rt PRIVATE GTA6RT_SOURCE_ROOT="${GTA6RT_ROOT}")
target_include_directories(gta6rt PRIVATE "${GTA6RT_ROOT}/d3d12_vulkan/platform")
set_source_files_properties(src/d3d12_trace_switch.cpp PROPERTIES INCLUDE_DIRECTORIES "${GTA6RT_ROOT}/portable/shims")
target_compile_options(gta6rt PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wno-unused-parameter>)
set_source_files_properties(src/governor/gpu_metal.mm PROPERTIES LANGUAGE CXX COMPILE_OPTIONS "-x;objective-c++;-fobjc-arc")
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
  target_link_libraries(gta6rt PUBLIC "-framework Metal" "-framework UIKit" "-framework QuartzCore" "-framework Foundation")
else()
  target_link_libraries(gta6rt PRIVATE "-framework Metal" "-framework IOKit")
endif()

set(_gta6rt_force_load gta6rt_shims_core gta6rt_shims_gdk gta6rt_d3d12_vulkan)
if(CMAKE_SYSTEM_NAME STREQUAL "iOS" AND TARGET gta6rt_d3d12_metal)
  list(APPEND _gta6rt_force_load gta6rt_d3d12_metal)
  target_link_libraries(gta6rt PUBLIC gta6rt_d3d12_select)
  target_compile_definitions(gta6rt PRIVATE GTA6RT_HOST_D3D12_SELECT=1)
endif()
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
  target_link_libraries(gta6rt PRIVATE gta6rt_build_options gta6rt_wincompat ${_gta6rt_force_load} gta6rt_media
    gta6rt_loader gta6rt_seh gta6rt_isa gta6rt_os gta6rt_portable)
endif()
# Executable on macOS; on iOS the options travel with the static library to the app's link (INTERFACE).
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
  set(_gta6rt_link_scope INTERFACE)
  target_link_libraries(gta6rt PUBLIC gta6rt_build_options gta6rt_wincompat ${_gta6rt_force_load} gta6rt_media
    gta6rt_loader gta6rt_seh gta6rt_isa gta6rt_os gta6rt_portable)
else()
  set(_gta6rt_link_scope PRIVATE)
endif()
target_link_options(gta6rt ${_gta6rt_link_scope} "LINKER:-no_warn_duplicate_libraries")
foreach(_lib IN LISTS _gta6rt_force_load)
  target_link_options(gta6rt ${_gta6rt_link_scope} "LINKER:-force_load,$<TARGET_FILE:${_lib}>")
endforeach()

# 8 MiB main-thread stack (the title's /STACK). x86_64: host image at 1 TiB like leonida's /BASE (-image_base needs
# -no_pie); gta6rt_os adds -pagezero_size 0x10000 so the title's 32-bit heap fits below 4 GiB (arm64 keeps the 4 GiB
# __PAGEZERO, the kernel refuses a smaller one). Unhinted mmaps still start near 0x108000000, so main.cpp also holds
# [0x140000000, 0x200000000) from a constructor until the exe and package DLLs are mapped.
# (iOS: the app owns the stack size and the layout, ios_entry.cpp runs the host on an 8 MiB thread; there is no
# vk_guard module either, a dlopen'ed interposer cannot be shipped in an app.)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
  target_link_options(gta6rt PRIVATE "LINKER:-stack_size,0x800000")
  if(GTA6RT_ARCH STREQUAL "x86_64")
    target_link_options(gta6rt PRIVATE "LINKER:-no_pie" "LINKER:-image_base,0x10000000000")
  endif()

  add_library(gta6rt_vkguard MODULE src/vk_guard.cpp)
  set_target_properties(gta6rt_vkguard PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}" PREFIX "lib" SUFFIX ".dylib"
    CXX_VISIBILITY_PRESET hidden)
  target_link_libraries(gta6rt_vkguard PRIVATE gta6rt_vulkan_headers)
  add_dependencies(gta6rt gta6rt_vkguard)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
  # The engine self-test (src/ios_selftest.cpp) as a program of its own: x86-64 code through FEXCore, nothing else linked. CI runs it
  # inside the iOS Simulator (tools/ios/run_sim_tests.py runs every app bundle named *_selftest); the app calls the same function from
  # its Setup page. Only the ISA and SEH layers are linked, so it stays small and does not need the title, a window or a GPU.
  add_executable(gta6rt_engine_selftest src/ios_selftest_cli.cpp src/ios_selftest.cpp)
  target_compile_features(gta6rt_engine_selftest PRIVATE cxx_std_20)
  target_compile_options(gta6rt_engine_selftest PRIVATE -Wall -Wextra)
  target_link_libraries(gta6rt_engine_selftest PRIVATE gta6rt_isa gta6rt_seh gta6rt_build_options)
  # The engine's iOS door run on a synthetic title (tools/ios/make_synthetic_title.py; not a game) inside the Simulator.
  add_executable(gta6rt_synth_title_test src/ios_synth_title_test.cpp)
  target_compile_features(gta6rt_synth_title_test PRIVATE cxx_std_20)
  target_compile_options(gta6rt_synth_title_test PRIVATE -Wall -Wextra)
  target_link_libraries(gta6rt_synth_title_test PRIVATE gta6rt)
  # What title_fixes.cpp changes in the title's code, on an image of small functions of our own.
  add_executable(gta6rt_title_fixes_test tests/title_fixes_test.cpp src/title_fixes.cpp src/title_graphics.cpp src/title_values.cpp)
  target_compile_features(gta6rt_title_fixes_test PRIVATE cxx_std_20)
  target_compile_options(gta6rt_title_fixes_test PRIVATE -Wall -Wextra)
  target_link_libraries(gta6rt_title_fixes_test PRIVATE gta6rt_isa gta6rt_build_options)
  # A game folder played without the app, its frames kept as pictures (CI: the test title of tools/ios/test_title).
  add_executable(gta6rt_play_title src/ios_play_title.mm)
  set_source_files_properties(src/ios_play_title.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  target_compile_features(gta6rt_play_title PRIVATE cxx_std_20)
  target_compile_options(gta6rt_play_title PRIVATE -Wall -Wextra)
  target_link_libraries(gta6rt_play_title PRIVATE gta6rt "-framework Foundation" "-framework Metal" "-framework QuartzCore")
  set(_gta6rt_hud_scope PUBLIC)
else()
  set(_gta6rt_hud_scope PRIVATE)
endif()
include(src/win/win.cmake)

add_subdirectory("${GTA6RT_ROOT}/hud" "${CMAKE_BINARY_DIR}/hud")
target_link_libraries(gta6rt ${_gta6rt_hud_scope} gta6rt_hud)

# iOS integration dependencies; host platform adaptation is still required.
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
  target_link_libraries(gta6rt PRIVATE via_ios_surface via_ios_streaming via_ios_bcdec)
  if(TARGET gta6rt_metal)
    target_link_libraries(gta6rt PRIVATE gta6rt_metal)
  endif()
endif()
