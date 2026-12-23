#!/bin/bash
# Builds MoltenVK (the official source at the pinned tag) for the iPhone and the Simulator, on a Mac with Xcode:
#   MVK_TAG=... MVK_COMMIT=... tools/ios/build_moltenvk.sh OUT      -> OUT/{device,sim}/{libMoltenVK.dylib,LICENSE}
set -euo pipefail
out="$1"
git clone --depth 1 --branch "$MVK_TAG" https://github.com/KhronosGroup/MoltenVK.git mvk
test "$(git -C mvk rev-parse HEAD)" = "$MVK_COMMIT"
(
  cd mvk
  ./fetchDependencies --ios --iossim
  # The iOS packaging script produces a dynamic framework, not a naked dylib (App Store rule); its binary is a dylib.
  for dest in "generic/platform=iOS" "generic/platform=iOS Simulator"; do
    xcodebuild build -project MoltenVKPackaging.xcodeproj -scheme "MoltenVK Package (iOS only)" \
      -destination "$dest" -configuration Release \
      CODE_SIGNING_ALLOWED=NO CODE_SIGNING_REQUIRED=NO -quiet
  done
)
mkdir -p "$out/device" "$out/sim"
find mvk/Package -path '*MoltenVK.framework/MoltenVK' -type f | while read -r f; do
  plat=$(xcrun vtool -arch arm64 -show-build "$f" | awk '/platform/ {p = $2} END {print p}')
  echo "$f -> platform $plat"
  case "$plat" in
    IOS) cp "$f" "$out/device/libMoltenVK.dylib" ;;
    IOSSIMULATOR) cp "$f" "$out/sim/libMoltenVK.dylib" ;;
  esac
done
test -f "$out/device/libMoltenVK.dylib"
for d in device sim; do
  [ -f "$out/$d/libMoltenVK.dylib" ] || continue
  install_name_tool -id @rpath/libMoltenVK.dylib "$out/$d/libMoltenVK.dylib"
  cp mvk/LICENSE "$out/$d/LICENSE"
  file "$out/$d/libMoltenVK.dylib"
  xcrun lipo -info "$out/$d/libMoltenVK.dylib"
  otool -L "$out/$d/libMoltenVK.dylib"
done
