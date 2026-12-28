#!/bin/sh
# Publishes out/ (from build.sh) as a GitHub release. Everyone's VocalRoll will offer it.
# Usage: ./release.sh "What is new"
set -e
cd "$(dirname "$0")"
VERSION=$(sed -n 's/^#define VR_VERSION "\(.*\)"$/\1/p' plugin/Version.h)
[ -z "$(git status --porcelain)" ] || { echo "Commit your changes first."; exit 1; }
[ "$(git rev-parse HEAD)" = "$(git rev-parse '@{u}')" ] || { echo "Push first."; exit 1; }
gh release create "v$VERSION" out/VocalRoll-Setup.exe out/VocalRoll-update.zip --repo karst/VocalRoll --target "$(git rev-parse HEAD)" --title "VocalRoll $VERSION" --notes "$1"
