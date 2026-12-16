#!/bin/bash
# Compile-checks (syntax only) one source file for iOS arm64 with the real iPhoneOS SDK.
# usage: tools/ios/sweep.sh <file>   ->  "OK <file>" or "FAIL <file> :: <first error>"
# Include paths per module mirror the CMake targets; this is a porting aid, not a build.
cd "$(dirname "$0")/../.." || exit 2
SDK=${IOS_SDK:-$(xcrun --sdk iphoneos --show-sdk-path)}
CLANG=${IOS_CLANG:-$(xcrun --sdk iphoneos -f clang)}
DEPLOY=${IOS_DEPLOYMENT_TARGET:-15.0}
f=$1; mod=${f%%/*}
INC="-Iinclude -Icompat/include -Iportable/src -I$mod/src -I$mod/include -I$mod -Ithird_party/DirectX-Headers/include/directx -Ithird_party/DirectX-Headers/include -Ithird_party/Vulkan-Headers/include"
case $mod in host|media) INC="$INC -Ishims_core/src -Ihud/include -Id3d12_vulkan/platform -Iportable/shims -Imetal/include -Iisa/common -Ihost/src/governor -Ihost/src/win";; esac
case $mod in
  shims_core) INC="$INC -Ishims_core/src";;
  shims_gdk) INC="$INC -Ishims_gdk/shared -Ishims_gdk/support -Ishims_gdk/xtaskqueue/Include -Ishims_gdk/xtaskqueue -Ishims_gdk/xtaskqueue/Source/Task -Ishims_gdk/xtaskqueue/Source/Common";;
  isa) INC="$INC -Iisa/common -Iisa/fexcore -Ithird_party/fex/include";;
esac
case $f in
  *.mm) LANG="-x objective-c++ -std=c++20 -stdlib=libc++ -fobjc-arc";;
  *.c) LANG="-x c";;
  *) LANG="-x c++ -std=c++20 -stdlib=libc++";;
esac
out=$("$CLANG" -target arm64-apple-ios$DEPLOY -isysroot "$SDK" $LANG -fsyntax-only -ferror-limit=1 $INC "$f" 2>&1 | grep -m1 -E 'error' | cut -c1-240)
if [ -z "$out" ]; then echo "OK $f"; else echo "FAIL $f :: $out"; fi
