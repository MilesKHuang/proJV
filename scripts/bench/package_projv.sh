#!/usr/bin/env bash
# Pack the Linux build into the tarball the Harbor adapter uploads.
# Layout inside the tarball: proJV_tui + projv_files/{squads,theme,pytool}
# Mirrors what cpack ships, so the binary finds its files next to itself.
set -euo pipefail

BUILD_DIR="${1:-/opt/projv-eval/build-projv}"
OUT="${2:-/opt/projv-eval/projv-linux.tar.gz}"
REPO="${3:-/mnt/d/ws/proJV}"
STAGE=/opt/projv-eval/stage

rm -rf "$STAGE"
mkdir -p "$STAGE/projv_files"

cp "$BUILD_DIR/proJV_tui" "$STAGE/proJV_tui"
chmod +x "$STAGE/proJV_tui"

for d in squads theme pytool; do
  if [ -d "$REPO/application/projv_files/$d" ]; then
    cp -r "$REPO/application/projv_files/$d" "$STAGE/projv_files/$d"
  fi
done

strip "$STAGE/proJV_tui" || true
tar czf "$OUT" -C "$STAGE" .
ls -l "$OUT"
tar tzf "$OUT" | head -8
