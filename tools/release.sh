#!/usr/bin/env bash
# Builds RocketStore and publishes it as a GitHub release of this repo (needs `gh auth login`).
# The version comes from app/Makefile (APP_VERSION); the tag is v<version>.
# Installed stores see the release in the catalog after the next catalog refresh and offer the update.
set -euo pipefail
cd "$(dirname "$0")/.."
repo=$(gh repo view --json nameWithOwner -q .nameWithOwner)
ver=$(grep -oP '^APP_VERSION := \K.*' app/Makefile)
tag="v$ver"
if gh release view "$tag" >/dev/null 2>&1; then echo "release $tag exists already" >&2; exit 1; fi
. toolchain/env.sh
( cd app && rm -f sce_sys/param.sfo && make clean >/dev/null 2>&1 || true; make -j4 GITHUB_REPO="$repo" )
pkg=$(ls app/IV0000-RCKT00001_00-*.pkg)
[ "$(head -c 4 "$pkg" | od -An -tx1 | tr -d " ")" = 7f434e54 ] || { echo "$pkg is not a PS4 package" >&2; exit 1; }
strings app/eboot.bin | grep -c "raw.githubusercontent.com/$repo/" >/dev/null || { echo "catalog URL missing in the build" >&2; exit 1; }
gh release create "$tag" "$pkg" --title "RocketStore $tag" --generate-notes
echo "published $tag from $repo"
