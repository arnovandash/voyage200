#!/bin/sh
# Boot the MAME v200 reference headless and save a screenshot.
# Usage: tools/mame/boot.sh [v310|v209]   (env KEY=ENTER, KEY_FRAME, SNAP_FRAME passed to snap.lua)
# Output: build/mame/snap/v200/NNNN.png. Needs resources/mame_rom/v200.zip (not in git).
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUT="$ROOT/build/mame"
mkdir -p "$OUT"
exec mame v200 -bios "${1:-v310}" -rompath "$ROOT/resources/mame_rom" \
  -snapshot_directory "$OUT/snap" -cfg_directory "$OUT/cfg" -nvram_directory "$OUT/nvram" \
  -video none -sound none -nothrottle -skip_gameinfo -seconds_to_run 120 \
  -autoboot_script "$ROOT/tools/mame/snap.lua"
