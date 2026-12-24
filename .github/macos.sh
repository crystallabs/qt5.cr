#!/usr/bin/env bash
# Runs macos.yml for this CI run, and passes or fails like it.
#
# GitHub often has no macOS runner to give, and fails the whole run for a job
# which got none.  So the macOS job is a run of its own: when it isn't given a
# runner in time, that run is removed and macOS is skipped.
#
# Usage: macos.sh [input=value...]
set -euo pipefail

wait_minutes="${MACOS_WAIT_MINUTES:-12}" # GitHub gives up after 15 or more
poll="${MACOS_POLL_SECONDS:-20}"
id="$GITHUB_RUN_ID-$GITHUB_RUN_ATTEMPT"
inputs=()
for input in "$@"; do
  id="$id-${input#*=}"
  inputs+=(-f "$input")
done

skip() {
  echo "::notice::macOS skipped: $1"
  exit 0
}

api="repos/$GH_REPO/actions"

# Prints nothing if the request fails, where `gh api` prints the error's JSON.
get() {
  local out
  if out="$(gh api "$api/$1" --jq "$2")"; then echo "$out"; fi
}

gh workflow run macos.yml --ref "$GITHUB_REF" -f "id=$id" -f "sha=$GITHUB_SHA" ${inputs[@]+"${inputs[@]}"}

run=""
for _ in {1..20}; do
  run="$(get "workflows/macos.yml/runs?event=workflow_dispatch&per_page=50" \
    "[.workflow_runs[] | select(.display_title == \"macOS $id\") | .id][0] // empty")"
  [ -n "$run" ] && break
  sleep "$poll"
done
if [ -z "$run" ]; then
  echo "::error::The macOS run didn't show up."
  exit 1
fi
url="https://github.com/$GH_REPO/actions/runs/$run"
echo "$url"

runner() { get "runs/$run/jobs" '.jobs[0].runner_name // empty'; }
status() { get "runs/$run" .status; }

deadline=$((SECONDS + wait_minutes * 60))
while [ -z "$(runner)" ]; do
  if [ "$SECONDS" -ge "$deadline" ] || [ "$(status)" = completed ]; then
    gh run cancel "$run" || true
    for _ in {1..15}; do
      [ "$(status)" = completed ] && break
      sleep "$poll"
    done
    # Kept, it would mark the commit as failed.
    gh run delete "$run" || true
    skip "GitHub had no runner for it."
  fi
  sleep "$poll"
done

echo "Running on $(runner)"
conclusion=""
while [ -z "$conclusion" ]; do
  sleep "$poll"
  conclusion="$(get "runs/$run" '.conclusion // empty')"
done
echo "macOS: $conclusion"
if [ "$conclusion" != success ]; then
  echo "::error::macOS: $conclusion, see $url"
  exit 1
fi
