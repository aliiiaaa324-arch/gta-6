cmake_minimum_required(VERSION 3.24)
project(VIaIOSSurface LANGUAGES C CXX OBJCXX)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
  message(FATAL_ERROR "Configure with -DCMAKE_SYSTEM_NAME=iOS and an Apple iOS SDK")
endif()
add_library(via_ios_surface STATIC MetalSurface.mm)
target_compile_options(via_ios_surface PRIVATE -fobjc-arc)
target_link_libraries(via_ios_surface PUBLIC "-framework UIKit" "-framework QuartzCore" "-framework Metal")
target_include_directories(via_ios_surface PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
add_library(via_ios_streaming STATIC compat_gta5/Source/StreamingBudget.c)
target_include_directories(via_ios_streaming PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/compat_gta5/Source)
target_link_libraries(via_ios_surface PUBLIC via_ios_streaming)
add_library(via_ios_bcdec STATIC third_party/bcdec/bcdec.c)
target_include_directories(via_ios_bcdec PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/bcdec)
target_link_libraries(via_ios_surface PUBLIC via_ios_bcdec)
target_sources(via_ios_surface PRIVATE BCMetalUpload.mm)
target_sources(via_ios_surface PRIVATE MetalWindow.mm)
target_include_directories(via_ios_surface PRIVATE ../metal/include ../include)
target_compile_features(via_ios_surface PRIVATE cxx_std_20)
set_target_properties(via_ios_surface PROPERTIES OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED YES)

# ---- The shader maker: ShaderMaker/{maker,textures}.py in an embedded Python, with SPIRV-Cross and SPIRV-Tools as functions of the app. --
set(SPVC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/spirv-cross)
add_library(via_ios_spirv_cross STATIC ShaderMaker/SpirvCross.cpp ${SPVC}/spirv_cross.cpp ${SPVC}/spirv_parser.cpp ${SPVC}/spirv_cross_parsed_ir.cpp
            ${SPVC}/spirv_cfg.cpp ${SPVC}/spirv_glsl.cpp ${SPVC}/spirv_msl.cpp ${SPVC}/spirv_cpp.cpp ${SPVC}/spirv_hlsl.cpp ${SPVC}/spirv_reflect.cpp
            ${SPVC}/spirv_cross_util.cpp)
target_include_directories(via_ios_spirv_cross PRIVATE ${SPVC})
set_target_properties(via_ios_spirv_cross PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)
set(SPVT ${CMAKE_CURRENT_SOURCE_DIR}/third_party/spirv-tools)
file(GLOB_RECURSE VIA_SPVT_SOURCES CONFIGURE_DEPENDS ${SPVT}/source/*.cpp)
add_library(via_ios_spirv_tools STATIC ShaderMaker/SpirvTools.cpp ${VIA_SPVT_SOURCES})
target_include_directories(via_ios_spirv_tools PRIVATE ${SPVT} ${SPVT}/include ${SPVT}/gen)
set_target_properties(via_ios_spirv_tools PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)
include(FetchContent)
FetchContent_Declare(via_python
  URL https://github.com/beeware/Python-Apple-support/releases/download/3.13-b20/Python-3.13-iOS-support.b20.tar.gz
  URL_HASH SHA256=817b564fc4cc89be39ae1b165c8e1840efcbbfa3dfdd4e66dc2937319ce229a5)
FetchContent_MakeAvailable(via_python)
set(VIA_PYTHON ${via_python_SOURCE_DIR}/Python.xcframework)
string(TOLOWER "${CMAKE_OSX_SYSROOT}" _via_sysroot_lower)
if(_via_sysroot_lower MATCHES "simulator")
  set(VIA_PYTHON_PART ${VIA_PYTHON}/ios-arm64_x86_64-simulator)
  set(VIA_PYTHON_SIMULATOR --simulator)
  if(CMAKE_OSX_ARCHITECTURES STREQUAL "x86_64")
    list(APPEND VIA_PYTHON_SIMULATOR --processor x86_64)
  endif()
else()
  set(VIA_PYTHON_PART ${VIA_PYTHON}/ios-arm64)
endif()
find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(VIA_TOOLS ${CMAKE_CURRENT_SOURCE_DIR}/../shaders_vk/translator/tools)
set(VIA_TABLES ${CMAKE_CURRENT_BINARY_DIR}/generated)
add_custom_command(OUTPUT ${VIA_TABLES}/bcpack_tables.inc
  COMMAND ${CMAKE_COMMAND} -E make_directory ${VIA_TABLES}
  COMMAND ${Python3_EXECUTABLE} -I -B ${VIA_TOOLS}/gen_bcpack_runtime_tables.py ${VIA_TABLES}/bcpack_tables.inc
  DEPENDS ${VIA_TOOLS}/gen_bcpack_runtime_tables.py ${VIA_TOOLS}/bcpack.py ${VIA_TOOLS}/bcpack_tables.py ${VIA_TOOLS}/bcpack_tables_bptc.py
  VERBATIM)
add_library(via_ios_shader_maker STATIC ShaderMaker/PythonHost.cpp ShaderMaker/ShaderMaker.cpp ShaderMaker/BcpackVotes.cpp
            ${VIA_TABLES}/bcpack_tables.inc)
target_include_directories(via_ios_shader_maker PUBLIC ShaderMaker PRIVATE ${VIA_PYTHON_PART}/Python.framework/Headers
                           ${CMAKE_CURRENT_SOURCE_DIR}/../portable/src ${VIA_TOOLS} ${VIA_TABLES})
target_compile_features(via_ios_shader_maker PRIVATE cxx_std_20)
target_link_libraries(via_ios_shader_maker PUBLIC via_ios_spirv_cross via_ios_spirv_tools)

# ---- The app: Pocket VI (launcher + game surface). The engine is linked here once the host builds for iOS. -----------
option(VIA_IOS_BUILD_APP "Build the PortBeta app bundle" ON)
if(VIA_IOS_BUILD_APP)
  file(GLOB VIA_UI_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/App/UI/*.mm)
  set(VIA_APP_SOURCES App/main.mm App/AppDelegate.mm App/EngineBridge.mm App/JitBridge.mm App/JitSetup.cpp App/GameFolder.cpp App/GameParts.cpp App/AddFiles.cpp App/FrameTest.cpp App/ArchiveExtract.cpp App/LibArchiveApi.cpp App/MemoryProbe.cpp App/GpuProbe.cpp App/TargetPhones.cpp App/RunLog.cpp App/Recovery.cpp App/ErrorReport.cpp App/LogLines.cpp App/SigningInfo.cpp App/PadProfile.cpp App/DevTests.cpp App/DevCode.cpp App/CodeDiff.cpp App/CodeEdits.cpp App/CodeText.cpp App/SetupChecks.cpp App/Options.cpp App/PadLayout.cpp App/PerfMeter.cpp ${VIA_UI_SOURCES})
  add_executable(PortBeta MACOSX_BUNDLE ${VIA_APP_SOURCES})
  set_source_files_properties(App/main.mm App/AppDelegate.mm App/EngineBridge.mm App/JitBridge.mm ${VIA_UI_SOURCES}
                              PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  target_compile_features(PortBeta PRIVATE cxx_std_20)
  # GpuProbe.cpp reads the Vulkan driver through function pointers only (dlopen): the headers are all it needs.
  # ../hud/include: the numbers the engine counts for the performance panel.
  # ../include is only for gta6rt/ios_jit.h, the record the engine fills in about its code memory (App/EngineBridge.h); ../portable/src
  # for the hash, the inflate and the table names that the code editor reads shader files with (App/CodeEdits.cpp).
  target_include_directories(PortBeta PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/App ${CMAKE_CURRENT_SOURCE_DIR}/App/UI
                             ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/Vulkan-Headers/include ${CMAKE_CURRENT_SOURCE_DIR}/../include
                             ${CMAKE_CURRENT_SOURCE_DIR}/../portable/src ${CMAKE_CURRENT_SOURCE_DIR}/../hud/include)
  target_link_libraries(PortBeta PRIVATE via_ios_surface via_ios_shader_maker
    "-framework UIKit" "-framework Foundation" "-framework UniformTypeIdentifiers" "-framework Metal" "-framework QuartzCore"
    "-framework GameController" "-framework CoreHaptics" "-framework OSLog"
    "-framework CoreText"
    # CGAffineTransform*/CGRect* (UIKit no longer re-exports CoreGraphics at link time: the first CI link of the UI failed on these)
    "-framework CoreGraphics")
  # MetalFX only for the developer checks (App/UI/DevTestCases.mm): linked weakly, so that a system without it still starts the app and
  # the check says "not supported" instead of the app failing to launch. The Simulator SDK has neither the headers nor the framework
  # (the first CI build of the screenshots job failed on '#import <MetalFX/MetalFX.h>'): a Simulator build leaves the check as a skip.
  # The same for the frame-pacing check: the Simulator SDK declares neither addPresentedHandler:, presentedTime nor
  # presentDrawable:afterMinimumDuration:, which it reads the display times back with (the second failure of that job).
  if(NOT _via_sysroot_lower MATCHES "simulator")
    target_link_options(PortBeta PRIVATE "LINKER:-weak_framework,MetalFX")
    target_compile_definitions(PortBeta PRIVATE VIA_HAVE_METALFX=1 VIA_HAVE_PRESENT_TIMING=1)
  endif()
  # Python is linked weakly: an app whose frameworks a signing tool dropped still opens and says so.
  target_link_options(PortBeta PRIVATE "-F${VIA_PYTHON_PART}" "LINKER:-weak_framework,Python" "LINKER:-rpath,@executable_path/Frameworks")
  add_custom_command(TARGET PortBeta POST_BUILD
    COMMAND ${Python3_EXECUTABLE} -I -B ${CMAKE_CURRENT_SOURCE_DIR}/../tools/ios/bundle_python.py "$<TARGET_BUNDLE_DIR:PortBeta>"
            ${VIA_PYTHON} ${VIA_PYTHON_SIMULATOR}
    COMMENT "Putting Python and the shader maker into the bundle" VERBATIM)
  # Inside the whole-tree build the engine (host/, a static library on iOS) is linked into the app; the standalone
  # `cmake -S ios` build has no gta6rt target and produces the launcher only.
  target_link_libraries(PortBeta PRIVATE $<TARGET_NAME_IF_EXISTS:gta6rt>)
  # The engine's functions are weak-imported (App/EngineBridge.h names them): the launcher-only build has none of them.
  file(READ App/EngineBridge.h _engine_door)
  string(REGEX REPLACE "//[^\n]*" "" _engine_door "${_engine_door}")
  string(REGEX MATCHALL "gta6rt_[a-z0-9_]+\\([^;]*weak_import" _engine_door "${_engine_door}")
  list(TRANSFORM _engine_door REPLACE "\\(.*" "")
  list(TRANSFORM _engine_door PREPEND "LINKER:-U,_")
  target_link_options(PortBeta PRIVATE ${_engine_door})
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/App/EngineBridge.h)
  # The Ninja and Makefile generators copy Info.plist into the bundle when they generate, so an edit of it has to re-run CMake.
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/App/Info.plist)
  set_target_properties(PortBeta PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/App/Info.plist
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "com.portbeta.app"
    XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS ${CMAKE_CURRENT_SOURCE_DIR}/App/Entitlements.plist
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1"
    XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC "YES")
  # The app icon: loose PNGs that CFBundleIcons in Info.plist names, copied next to the executable after the link (the same on the
  # Xcode and the Ninja generators; code signing, where it happens, runs after this). tools/ios/check_bundle.py checks the result.
  # With them the small program of ours, and its shaders, that the frame test runs (App/UI/FrameTestScreen.h).
  add_custom_command(TARGET PortBeta POST_BUILD
    COMMAND ${CMAKE_COMMAND} "-DBUNDLE=$<TARGET_BUNDLE_DIR:PortBeta>"
            "-DICON_DIR=${CMAKE_CURRENT_SOURCE_DIR}/App/Resources"
            "-DFRAME_TEST=${CMAKE_CURRENT_SOURCE_DIR}/../tools/ios/test_title/package"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/copy_resources.cmake"
    COMMENT "Copying the app icon and the frame test's program into the bundle" VERBATIM)
  # Unit tests of the app's plain C++ core. They are small iOS programs; CI's sim-tests job runs every *_test it finds
  # in the iOS Simulator (tools/ios/run_sim_tests.py), and the host-tests job compiles them with clang++ on macOS.
  add_executable(portbeta_pad_profile_test App/tests/pad_profile_test.cpp App/PadProfile.cpp)
  # The places, sizes and inputs of the on-screen buttons.
  add_executable(portbeta_pad_layout_test App/tests/pad_layout_test.cpp App/PadLayout.cpp)
  add_executable(portbeta_perf_meter_test App/tests/perf_meter_test.cpp App/PerfMeter.cpp)
  add_executable(portbeta_frame_test_test App/tests/frame_test_test.cpp App/FrameTest.cpp App/PerfMeter.cpp)
  add_executable(portbeta_memory_probe_test App/tests/memory_probe_test.cpp App/MemoryProbe.cpp)
  target_include_directories(portbeta_memory_probe_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../include)
  add_executable(portbeta_gpu_probe_test App/tests/gpu_probe_test.cpp App/GpuProbe.cpp)
  add_executable(portbeta_target_phones_test App/tests/target_phones_test.cpp App/TargetPhones.cpp)
  add_executable(portbeta_error_report_test App/tests/error_report_test.cpp App/ErrorReport.cpp)
  add_executable(portbeta_run_log_test App/tests/run_log_test.cpp App/RunLog.cpp)
  add_executable(portbeta_log_lines_test App/tests/log_lines_test.cpp App/LogLines.cpp)
  add_executable(portbeta_signing_info_test App/tests/signing_info_test.cpp App/SigningInfo.cpp)
  add_executable(portbeta_jit_setup_test App/tests/jit_setup_test.cpp App/JitSetup.cpp)
  # What the Setup and Play pages say for each state of things, and the table of settings with what a run starts with.
  add_executable(portbeta_setup_checks_test App/tests/setup_checks_test.cpp App/SetupChecks.cpp App/GameParts.cpp App/GameFolder.cpp App/JitSetup.cpp App/SigningInfo.cpp App/TargetPhones.cpp)
  # Which files of a copy are missing, cut short, empty inside or in another folder.
  add_executable(portbeta_game_parts_test App/tests/game_parts_test.cpp App/GameParts.cpp App/GameFolder.cpp)
  add_executable(portbeta_heat_rule_test App/tests/heat_rule_test.cpp)
  add_executable(portbeta_recovery_test App/tests/recovery_test.cpp App/Recovery.cpp App/Options.cpp)
  add_executable(portbeta_options_test App/tests/options_test.cpp App/Options.cpp ../host/src/title_graphics.cpp ../host/src/title_values.cpp)
  # The runner of the developer suite (App/DevTests.h): its marker files, the list of checks that ended the app, the report.
  add_executable(portbeta_dev_tests_test App/tests/dev_tests_test.cpp App/DevTests.cpp)
  # The hash behind the developer code (App/DevCode.h): SHA-256, HMAC and PBKDF2 against the published test vectors.
  add_executable(portbeta_dev_code_test App/tests/dev_code_test.cpp App/DevCode.cpp)
  # The coding menu's core (App/CodeEdits.h, CodeText.h, CodeDiff.h). The first also reads its overlay back with the engine's own manifest reader.
  add_executable(portbeta_code_edits_test App/tests/code_edits_test.cpp App/CodeEdits.cpp ../shaderc_msl/src/catalog.cpp)
  target_include_directories(portbeta_code_edits_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../portable/src
                             ${CMAKE_CURRENT_SOURCE_DIR}/../shaderc_msl/include)
  add_executable(portbeta_code_text_test App/tests/code_text_test.cpp App/CodeText.cpp)
  add_executable(portbeta_code_diff_test App/tests/code_diff_test.cpp App/CodeDiff.cpp)
  # ZIP/RAR unpacking through the system libarchive (loaded with dlopen, so no link dependency). It reads the fixtures that
  # tools/ios/make_archive_fixtures.py writes (the Simulator job makes them in /tmp/via-archive-fixtures before it runs the tests).
  add_executable(portbeta_archive_extract_test App/tests/archive_extract_test.cpp App/ArchiveExtract.cpp App/LibArchiveApi.cpp)
  target_include_directories(portbeta_archive_extract_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/App)
  target_include_directories(portbeta_gpu_probe_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/Vulkan-Headers/include)
  foreach(t portbeta_pad_profile_test portbeta_pad_layout_test portbeta_perf_meter_test portbeta_frame_test_test portbeta_memory_probe_test portbeta_gpu_probe_test portbeta_target_phones_test portbeta_error_report_test portbeta_run_log_test portbeta_recovery_test portbeta_log_lines_test portbeta_signing_info_test portbeta_jit_setup_test portbeta_setup_checks_test portbeta_game_parts_test portbeta_heat_rule_test portbeta_options_test portbeta_archive_extract_test portbeta_dev_tests_test portbeta_dev_code_test portbeta_code_edits_test portbeta_code_text_test portbeta_code_diff_test)
    target_compile_features(${t} PRIVATE cxx_std_20)
  endforeach()
  # The engine's window shim (d3d12_vulkan/platform/ios_window.mm) on its own: windows made on the title's thread, the layer the app
  # hands over, the wait for the main queue. It needs UIKit and a Metal device, so only the Simulator job runs it (not host-tests).
  add_executable(portbeta_ios_window_test App/tests/ios_window_test.mm ../d3d12_vulkan/platform/ios_window.mm)
  set_source_files_properties(App/tests/ios_window_test.mm ../d3d12_vulkan/platform/ios_window.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  target_include_directories(portbeta_ios_window_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../d3d12_vulkan/platform)
  target_link_libraries(portbeta_ios_window_test PRIVATE "-framework UIKit" "-framework Foundation" "-framework Metal"
                        "-framework QuartzCore" "-framework CoreGraphics")
  target_compile_features(portbeta_ios_window_test PRIVATE cxx_std_20)
  set_target_properties(portbeta_ios_window_test PROPERTIES OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED YES)
endif()
