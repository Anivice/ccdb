#!/usr/bin/env bash
set -euo pipefail

# Keep the asset basenames and eight-character commit ID used by upgrade.cpp.
tag="$1.MaxmindGeoIPAwareSort.${GITHUB_SHA:0:8}"
shift
if gh release view "$tag" >/dev/null 2>&1; then
    gh release upload "$tag" "$@" --clobber
else
    gh release create "$tag" "$@" --target "$GITHUB_SHA" --title "$tag" --prerelease
fi
