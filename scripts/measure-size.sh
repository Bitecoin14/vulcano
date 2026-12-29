#!/usr/bin/env bash
# S3 on Linux: size and start-up time of a program with everything version 1.0 needs. Limits: docs/plan/PERFORMANCE.md.
# Run as root to include cold starts (it empties the disk cache first): measure-size.sh <user>
set -euo pipefail
user="${1:-$USER}"; home="$(getent passwd "$user" | cut -d: -f6)"
out="$(mktemp -d)"; trap 'rm -rf "$out"' EXIT
mkdir "$out/vulcano"
strip -o "$out/vulcano/vulcano" "$home/build/linux-gui/bin/s3_size"
mkdir "$out/vulcano/licences"
for f in "$home"/build/linux-gui/vcpkg_installed/x64-linux-release/share/*/copyright; do
    cp "$f" "$out/vulcano/licences/$(basename "$(dirname "$f")").txt"
done
tar -C "$out" -cf - vulcano | xz -T0 -9 >"$out/vulcano.tar.xz"
echo "Installed: $(du -sb "$out/vulcano" | awk '{printf "%.1f", $1/1e6}') MB, download: $(stat -c %s "$out/vulcano.tar.xz" | awk '{printf "%.1f", $1/1e6}') MB"
echo "System libraries it needs: $(ldd "$out/vulcano/vulcano" | grep -c '=>')"
chmod -R a+rX "$out"
start() { su "$user" -c "LIBGL_ALWAYS_SOFTWARE=1 xvfb-run -a -s '-screen 0 1400x900x24' $out/vulcano/vulcano --start-only" 2>/dev/null | grep -oE '[0-9]+ ms'; }
if [ "$(id -u)" = 0 ]; then
    for i in 1 2 3; do sync; echo 3 >/proc/sys/vm/drop_caches; echo "Cold start $i: $(start)"; done
    for i in 1 2 3; do echo "Warm start $i: $(start)"; done
fi
