#!/usr/bin/env bash
# Builds and tests on Linux. Usage: build.sh [linux|linux-gui] [extra ctest arguments]
set -euo pipefail
preset="${1:-linux}"; shift || true
export VCPKG_ROOT="${VCPKG_ROOT:-$HOME/vcpkg}" VCPKG_DISABLE_METRICS=1
cd "$(dirname "$0")/.."
cmake --preset "$preset" >"$HOME/build/$preset-configure.log" 2>&1 || { tail -40 "$HOME/build/$preset-configure.log"; exit 1; }
cmake --build "$HOME/build/$preset"
# A virtual screen with software OpenGL, as on a server without a graphics card.
LIBGL_ALWAYS_SOFTWARE=1 xvfb-run -a -s "-screen 0 1280x1024x24" \
    ctest --test-dir "$HOME/build/$preset" --output-on-failure -j 4 "$@"
