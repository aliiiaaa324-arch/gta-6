#!/bin/bash
rm -rf out; mkdir -p out
bash .github/speed/build.sh || exit 1
BIN="$PWD/$(find build/mac -name gta6rt -type f -perm -u+x | head -1)"; export BIN
codesign --force --sign - "$BIN"
. .github/speed/play.sh
. .github/speed/what.sh
