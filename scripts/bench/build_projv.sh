#!/usr/bin/env bash
# Build proJV for Linux and pack what the Harbor adapter uploads into each
# task container: proJV_tui + projv_files/{squads,theme,pytool}.
set -euo pipefail

REPO="${REPO:-/mnt/d/ws/proJV}"
EVAL="${EVAL:-/opt/projv-eval}"
BUILD="$EVAL/build-projv"
STAGE="$EVAL/stage"
OUT="$EVAL/projv-linux.tar.gz"

cmake -S "$REPO" -B "$BUILD" \
  -DCMAKE_BUILD_TYPE=Release \
  -DPROJV_BUILD_STUDIO=OFF \
  -DPROJV_BUILD_EXAMPLES=OFF >/dev/null
cmake --build "$BUILD" --parallel "$(nproc)" >/dev/null

rm -rf "$STAGE"
mkdir -p "$STAGE/projv_files"
cp "$BUILD/proJV_tui" "$STAGE/proJV_tui"
chmod +x "$STAGE/proJV_tui"
for d in squads theme pytool; do
  [ -d "$REPO/application/projv_files/$d" ] && \
    cp -r "$REPO/application/projv_files/$d" "$STAGE/projv_files/$d"
done
strip "$STAGE/proJV_tui" || true
tar czf "$OUT" -C "$STAGE" .
ls -l "$OUT"
