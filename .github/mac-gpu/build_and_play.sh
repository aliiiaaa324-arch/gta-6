#!/bin/bash
DEVELOPER_DIR=$(ls -d /Applications/Xcode_26*.app | sort -V | tail -1)/Contents/Developer; export DEVELOPER_DIR
rm -rf shots; mkdir -p shots "$RUNNER_TEMP/half"
clang++ -std=c++20 -O2 -fobjc-arc -framework Foundation -framework Metal .github/mac-gpu/half.mm -o "$RUNNER_TEMP/half/half" > shots/half.log 2>&1 && perl -e 'alarm 400; exec @ARGV' "$RUNNER_TEMP/half/half" .github/mac-gpu/half.metal >> shots/half.log 2>&1
tail -3 shots/half.log
exit 0
