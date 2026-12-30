#!/usr/bin/env bash
# Builds the shader maker as the app has it (embedded Python, SPIRV-Cross and SPIRV-Tools as functions) for this computer and compares what it makes
# with what the computer's tools make: ios/ShaderMaker/tests/run.sh BUILD_FOLDER   (the stores stay in BUILD_FOLDER/stores)
# Needs g++, Python 3.13 with its shared library, llvm-mc (LLVM_MC), glslangValidator and SPIRV-Tools. PYTHON names the Python.
set -euo pipefail
root=$(cd "$(dirname "$0")/../../.." && pwd)
mkdir -p "$1"
build=$(cd "$1" && pwd)
python=${PYTHON:-python3.13}
spvc=$root/ios/third_party/spirv-cross
spvt=$root/ios/third_party/spirv-tools
maker=$root/ios/ShaderMaker
eval "$("$python" -I -c 'import sysconfig as s; print("include=%s lib=%s version=%s" % (s.get_path("include"), s.get_config_var("LIBDIR"), s.get_config_var("LDVERSION")))')"
cd "$build"
tools=$root/shaders_vk/translator/tools
"$python" -I -B "$tools/gen_bcpack_runtime_tables.py" bcpack_tables.inc
{
  for f in "$spvc"/main.cpp "$spvc"/spirv_*.cpp "$maker"/SpirvCross.cpp; do echo "-std=c++17 -w -I$spvc -DHAVE_SPIRV_CROSS_GIT_VERSION $f"; done
  for f in "$maker"/PythonHost.cpp "$maker"/ShaderMaker.cpp "$maker"/BcpackVotes.cpp "$maker"/tests/{shader_maker,scripts}_test.cpp "$root"/shaderc_msl/src/catalog.cpp; do
    echo "-std=c++20 -Wall -Wextra -Werror -Wno-missing-field-initializers -I$include -I$maker -isystem $root/portable/src -isystem $tools -isystem $build -I$root/shaderc_msl/include $f"
  done
} | xargs -P "$(getconf _NPROCESSORS_ONLN)" -I{} sh -c 'g++ -O1 -g -c {} -o "$(basename "$(echo "{}" | sed "s/.* //")" .cpp).o"'
g++ main.o spirv_*.o -o spirv-cross
mkdir -p spirv-tools
find "$maker/SpirvTools.cpp" "$spvt/source" -name '*.cpp' | xargs -P "$(getconf _NPROCESSORS_ONLN)" -I{} sh -c 'g++ -O1 -std=c++17 -w -I"$1" -I"$1/include" -I"$1/gen" -c "$2" -o "spirv-tools/$(echo "${2#"$1"/}" | tr / _).o"' _ "$spvt" {}
for test in shader_maker_test scripts_test; do
  g++ $test.o catalog.o ShaderMaker.o PythonHost.o BcpackVotes.o SpirvCross.o spirv_*.o spirv-tools/*.o -L"$lib" "-lpython$version" -lpthread "-Wl,-rpath,$lib" -o $test
done
SHADERC_SPIRV_CROSS=$build/spirv-cross PATH=$build:$PATH "$python" -B "$maker/tests/maker_test.py" --app "$build" --keep "$build/stores"
