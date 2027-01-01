#!/bin/bash
cd "$GITHUB_WORKSPACE" || exit 1
end=$((SECONDS + ${MINUTES:-330} * 60))
seen=$(git ls-remote origin refs/heads/probe/speed-next | cut -f1)
while :; do
  echo "== $(date -u +%T) $(git log -1 --format='%h %s')"
  bash .github/speed/run.sh 2>&1 | tee "$RUNNER_TEMP/session.log"
  bash .github/speed/publish.sh
  while :; do
    [ $SECONDS -gt $end ] && exit 0
    new=$(git ls-remote origin refs/heads/probe/speed-next | cut -f1)
    [ -n "$new" ] && [ "$new" != "$seen" ] && break
    sleep 8
  done
  seen=$new
  git fetch -q --depth 1 origin "$new" || continue
  [ "$(git log -1 --format=%s "$new")" = stop ] && exit 0
  git checkout -q --force "$new"
done
