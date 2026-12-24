#!/bin/bash
# Starts the macOS jobs of the last release again while its universal .dmg is missing, when GitHub had no Mac to give them.
# What already succeeded (one architecture, Windows, Linux) is kept. Run by .github/workflows/macos-retry.yml.
#   DRY=1: says what it would do.
set -euo pipefail
repo=${GITHUB_REPOSITORY:-Luigi084-2/SectorRig}
release=$(gh api "repos/$repo/releases/latest")
tag=$(jq -r .tag_name <<<"$release")
if jq -e '.assets | any(.name | endswith("-macos-universal.dmg"))' <<<"$release" >/dev/null; then echo "$tag: the universal .dmg is there."; exit 0; fi
sha=$(gh api "repos/$repo/commits/$tag" --jq .sha)
run=$(gh api "repos/$repo/actions/workflows/build.yml/runs?head_sha=$sha&per_page=20" --jq '[.workflow_runs[] | select(.event == "push" or .event == "workflow_dispatch")][0] // empty')
[ -n "$run" ] || { echo "$tag: no build found."; exit 0; }
id=$(jq -r .id <<<"$run"); attempt=$(jq -r .run_attempt <<<"$run")
if [ "$(jq -r .status <<<"$run")" != completed ]; then echo "$tag: still being built (attempt $attempt)."; exit 0; fi
if [ "$(jq -r .conclusion <<<"$run")" = success ]; then echo "$tag: the build succeeded without a .dmg: nothing to start again."; exit 0; fi
if [ "$attempt" -ge 49 ]; then echo "::warning::$tag: 49 attempts already, GitHub accepts no more than 50."; exit 0; fi
jobs=$(gh api "repos/$repo/actions/runs/$id/jobs?per_page=100")
# A job that ran and failed is a real error: starting it again would change nothing. Except on macOS 26, used every
# other time: the next attempt goes to macOS 15.
real=$(jq -r '.jobs[] | select(.conclusion == "failure" and (.steps | length) > 0 and (.labels | any(startswith("macos-26")) | not)) | .name' <<<"$jobs")
if [ -n "$real" ]; then echo "::warning::$tag: a real error, to be looked at: $real"; exit 0; fi
echo "$tag: no .dmg, no Mac was given (attempt $attempt): started again."
[ -n "${DRY:-}" ] || gh api -X POST "repos/$repo/actions/runs/$id/rerun-failed-jobs" >/dev/null
