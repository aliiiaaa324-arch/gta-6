#!/bin/bash
printf 'A small test program of ours, drawn by the engine (arm64, FEXCore, Metal) on the GPU of a GitHub runner, commit %s. Not a phone, and nothing from a game.\n' "$(git rev-parse HEAD)" > out/README.txt
cp "$RUNNER_TEMP/session.log" out/session.log 2>/dev/null
export GIT_INDEX_FILE="$RUNNER_TEMP/out.index" GIT_AUTHOR_NAME="github-actions[bot]" GIT_COMMITTER_NAME="github-actions[bot]"
export GIT_AUTHOR_EMAIL="41898282+github-actions[bot]@users.noreply.github.com" GIT_COMMITTER_EMAIL="41898282+github-actions[bot]@users.noreply.github.com"
rm -f "$GIT_INDEX_FILE"
for f in out/*; do git update-index --add --cacheinfo "100644,$(git hash-object -w "$f"),$(basename "$f")"; done
git push -q -f origin "$(git commit-tree "$(git write-tree)" -m "What a picture costs, for $(git rev-parse HEAD)"):refs/heads/ci-speed"
