#!/usr/bin/env bash
# Prepares Ubuntu 24.04 for building. Uses only Ubuntu's own package archive and Microsoft's vcpkg.
# Run as root. Usage: setup-ubuntu.sh [build user]
set -euo pipefail
user="${1:-cad}"
vcpkg_tag=2026.10.16

export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y -qq --no-install-recommends \
    build-essential git curl ca-certificates zip unzip tar pkg-config python3 python3-venv \
    autoconf autoconf-archive automake libtool bison flex gperf linux-libc-dev ninja-build cmake \
    libx11-dev libxext-dev libxi-dev libxrender-dev libxkbcommon-dev libxkbcommon-x11-dev '^libxcb.*-dev' \
    libx11-xcb-dev libgl1-mesa-dev libglu1-mesa-dev libegl1-mesa-dev libwayland-dev wayland-protocols \
    xvfb libgl1-mesa-dri mesa-utils fonts-dejavu-core >/dev/null

id -u "$user" >/dev/null 2>&1 || useradd --create-home --shell /bin/bash "$user"
su - "$user" -c "
    set -e
    [ -d ~/vcpkg ] || git clone --quiet https://github.com/microsoft/vcpkg.git ~/vcpkg
    cd ~/vcpkg
    git -c advice.detachedHead=false checkout --quiet $vcpkg_tag
    ./bootstrap-vcpkg.sh -disableMetrics >/dev/null
    ./vcpkg version | head -1"
gcc --version | head -1
cmake --version | head -1
