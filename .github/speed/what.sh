# How late this machine ends a plain wait, without the engine.
clang++ -std=c++20 -O1 .github/speed/late.cpp -o "$RUNNER_TEMP/late" && "$RUNNER_TEMP/late" | tee -a out/rates.log
