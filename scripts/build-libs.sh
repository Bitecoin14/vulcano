#!/usr/bin/env bash
# Builds the libraries listed in vcpkg.json. Results are cached, so later runs take seconds.
# Usage: build-libs.sh [parallel jobs]
set -euo pipefail
source_dir="$(cd "$(dirname "$0")/.." && pwd)"
export VCPKG_ROOT="${VCPKG_ROOT:-$HOME/vcpkg}" VCPKG_DISABLE_METRICS=1 VCPKG_MAX_CONCURRENCY="${1:-$(nproc)}"
common=(--x-manifest-root="$source_dir" --triplet x64-linux-release --host-triplet x64-linux-release --no-print-usage)
echo "core: start $(date +%T)"
"$VCPKG_ROOT/vcpkg" install "${common[@]}" --x-install-root="$HOME/build/linux/vcpkg_installed"
echo "core: done $(date +%T)"
"$VCPKG_ROOT/vcpkg" install "${common[@]}" --x-feature=gui --x-install-root="$HOME/build/linux-gui/vcpkg_installed"
echo "gui: done $(date +%T)"
