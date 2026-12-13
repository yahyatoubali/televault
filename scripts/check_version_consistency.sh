#!/usr/bin/env bash
# F-18: the root CMakeLists.txt project() VERSION is the single source
# of truth for the TeleVault version. This script fails (exit 1, naming
# the file) when any checked copy disagrees, and asserts that the old
# hardcoded defaults are gone. Run by release.yml on every tag; can
# also be run by hand:  scripts/check_version_consistency.sh [tag-version]
set -u
cd "$(dirname "$0")/.."

fail=0
mismatch() { echo "MISMATCH: $1 has '$2', CMakeLists.txt project() has '$CMAKE_VERSION'"; fail=1; }

CMAKE_VERSION="$(awk '/^project\(/{inproj=1} inproj && /VERSION/{print; exit}' CMakeLists.txt | sed -E 's/.*VERSION[[:space:]]+([0-9]+\.[0-9]+\.[0-9]+).*/\1/')"
if [ -z "$CMAKE_VERSION" ]; then
    echo "ERROR: could not extract project() VERSION from CMakeLists.txt"
    exit 1
fi
echo "CMake project() version: $CMAKE_VERSION"

# Git tag context (argument, or GITHUB_REF)
TAG_VERSION="${1:-}"
if [ -z "$TAG_VERSION" ] && [ -n "${GITHUB_REF:-}" ]; then
    TAG_VERSION="${GITHUB_REF#refs/tags/}"
fi
TAG_VERSION="${TAG_VERSION#v}"
if [ -n "$TAG_VERSION" ] && [ "$TAG_VERSION" != "$CMAKE_VERSION" ]; then
    mismatch "git tag" "$TAG_VERSION"
fi

# Homebrew formula
if [ -f Formula/televault.rb ]; then
    FV="$(grep -E '^[[:space:]]*version "' Formula/televault.rb | head -n1 | sed -E 's/.*version "([^"]+)".*/\1/')"
    [ "$FV" = "$CMAKE_VERSION" ] || mismatch "Formula/televault.rb" "$FV"
fi

# Arch packaging (every PKGBUILD present)
while IFS= read -r pkgbuild; do
    PV="$(grep -E '^pkgver=' "$pkgbuild" | head -n1 | cut -d= -f2)"
    [ "$PV" = "$CMAKE_VERSION" ] || mismatch "$pkgbuild" "$PV"
done < <(find packaging -name 'PKGBUILD*' -type f 2>/dev/null)

# The old hardcoded defaults must stay gone (absence checks)
if grep -qE 'VERSION="\$\{1:-' scripts/package_release.sh; then
    echo "MISMATCH: scripts/package_release.sh still carries a default VERSION"
    fail=1
fi
if grep -qE 'VERSION="\$\{2:-' scripts/build_docker.sh; then
    echo "MISMATCH: scripts/build_docker.sh still carries a default VERSION"
    fail=1
fi
if grep -qE 'VERSION="[0-9]+\.[0-9]+\.[0-9]+"' scripts/install.sh; then
    echo "MISMATCH: scripts/install.sh still carries a hardcoded VERSION fallback"
    fail=1
fi

# README carries no hardcoded version (dynamic badge + resolved snippet)
if grep -qE 'badge/version-[0-9]|televault-v[0-9]+\.[0-9]+\.[0-9]+' README.md; then
    echo "MISMATCH: README.md hardcodes a version (badge or download example)"
    fail=1
fi

if [ "$fail" -eq 0 ]; then
    echo "All version copies agree: $CMAKE_VERSION"
fi
exit "$fail"
