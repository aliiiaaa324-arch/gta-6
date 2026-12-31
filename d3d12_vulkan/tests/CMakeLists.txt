add_executable(d3d12vk_present_clear_test present_clear_test.cpp)
target_link_libraries(d3d12vk_present_clear_test PRIVATE gta6rt_d3d12_vulkan gta6rt_d3d12_vulkan_headers)
target_compile_options(d3d12vk_present_clear_test PRIVATE
  -include "${CMAKE_CURRENT_SOURCE_DIR}/../platform/win32_host.h" -Wno-deprecated-declarations)

add_executable(d3d12vk_register_test register_test.cpp)
target_link_libraries(d3d12vk_register_test PRIVATE gta6rt_d3d12_vulkan gta6rt_d3d12_vulkan_headers gta6rt_shims_core
  gta6rt_isa gta6rt_os)

# The arm64 wall run for real: the device proxy over a fake host device, its table entries entered as guest code through the ISA
# (see the comment at the top of the file). arm64 only; on x86-64 the program says so and passes.
add_executable(d3d12vk_xs_wall_test xs_wall_test.cpp)
target_link_libraries(d3d12vk_xs_wall_test PRIVATE gta6rt_d3d12_vulkan gta6rt_d3d12_vulkan_headers gta6rt_shims_core
  gta6rt_isa gta6rt_os)
target_compile_options(d3d12vk_xs_wall_test PRIVATE
  -include "${CMAKE_CURRENT_SOURCE_DIR}/../platform/win32_host.h" -Wno-deprecated-declarations)

# The frame-rate floor of the frame pacer (PORTBETA_TARGET_FPS), on a manual clock: header-only logic, no host objects.
add_executable(d3d12vk_frame_pacer_cap_test frame_pacer_cap_test.cpp)
target_compile_features(d3d12vk_frame_pacer_cap_test PRIVATE cxx_std_20)
target_include_directories(d3d12vk_frame_pacer_cap_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../src")

# The steady frame rate, alone and with the pacer around a made-up title, on a manual clock.
add_executable(d3d12vk_steady_rate_test steady_rate_test.cpp)
target_compile_features(d3d12vk_steady_rate_test PRIVATE cxx_std_20)
target_include_directories(d3d12vk_steady_rate_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../src")

add_executable(d3d12vk_scene_load_test scene_load_test.cpp)
target_compile_features(d3d12vk_scene_load_test PRIVATE cxx_std_20)

add_executable(d3d12vk_pso_accounting_test pso_accounting_test.cpp)
target_compile_features(d3d12vk_pso_accounting_test PRIVATE cxx_std_20)

add_executable(d3d12vk_fault_guard_test fault_guard_test.cpp)
target_link_libraries(d3d12vk_fault_guard_test PRIVATE gta6rt_d3d12_vulkan gta6rt_isa gta6rt_os)
target_include_directories(d3d12vk_fault_guard_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../platform")

add_executable(d3d12vk_rect_list_vertex_test rect_list_vertex_test.cpp)
target_include_directories(d3d12vk_rect_list_vertex_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../src")
target_compile_options(d3d12vk_rect_list_vertex_test PRIVATE -include cstring)

add_executable(d3d12vk_rts0_deserializer_test rts0_deserializer_test.cpp)
target_link_libraries(d3d12vk_rts0_deserializer_test PRIVATE gta6rt_d3d12_vulkan gta6rt_d3d12_vulkan_headers
  gta6rt_shims_core gta6rt_isa gta6rt_os)
target_include_directories(d3d12vk_rts0_deserializer_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../platform")

add_executable(d3d12vk_jthread_compat_test jthread_compat_test.cpp)
target_compile_features(d3d12vk_jthread_compat_test PRIVATE cxx_std_20)
target_include_directories(d3d12vk_jthread_compat_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../platform")
add_executable(d3d12vk_jthread_fallback_test jthread_compat_test.cpp)
target_compile_features(d3d12vk_jthread_fallback_test PRIVATE cxx_std_20)
target_compile_definitions(d3d12vk_jthread_fallback_test PRIVATE GTA6RT_JTHREAD_FORCE_COMPAT=1)
target_include_directories(d3d12vk_jthread_fallback_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../platform")
