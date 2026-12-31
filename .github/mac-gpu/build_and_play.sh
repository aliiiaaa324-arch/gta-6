#!/bin/bash
DEVELOPER_DIR=$(ls -d /Applications/Xcode_26*.app | sort -V | tail -1)/Contents/Developer; export DEVELOPER_DIR
rm -rf shots; mkdir -p shots "$RUNNER_TEMP/half"
clang++ -std=c++20 -O2 -fobjc-arc -framework Foundation -framework Metal shaderc_msl/tests/half/half_test.mm -o "$RUNNER_TEMP/half/half" > shots/half.log 2>&1 && perl -e 'alarm 400; exec @ARGV' "$RUNNER_TEMP/half/half" shaderc_msl/tests/half/half.metal >> shots/half.log 2>&1; echo "exit $?" >> shots/half.log
clang++ -std=c++20 -O2 -fobjc-arc -framework Foundation -framework Metal .github/mac-gpu/compare.mm -o "$RUNNER_TEMP/half/compare" || exit 1
for z in .github/mac-gpu/sets/*.zip; do
  n=$(basename "$z" .zip); rm -rf "$RUNNER_TEMP/half/$n"; unzip -q "$z" -d "$RUNNER_TEMP/half/$n"
  "$RUNNER_TEMP/half/compare" "$RUNNER_TEMP/half/$n" "$(cat .github/mac-gpu/groups.txt)" > "shots/$n.log" 2>&1; tail -1 "shots/$n.log"
done
exit 0
