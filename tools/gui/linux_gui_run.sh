#!/bin/bash
# The Generate WavPak GUI run at MacBook screen sizes, on Linux under Xvfb (Milestone 5).
#
# CI's macOS runners have a 1024x768 display, so the app can't open a 1440x900 window there; the Mac job runs the
# whole GUI test at that size (the app's own default window), and this script runs the same test, from the same
# source, at the MacBook sizes. Rendering is the same Dear ImGui code with the same fonts; only the OpenGL driver
# (Mesa llvmpipe) differs.
#
#   tools/gui/linux_gui_run.sh <output folder> [sizes...]
#
# Needs: libsdl2-dev libsndfile1-dev libsamplerate0-dev libjansson-dev libcurl4-openssl-dev libgtk2.0-dev xvfb
set -euo pipefail
OUT="${1:?output folder}"
shift
SIZES="${*:-1280x800 1440x900 1512x982 1728x1117}"
mkdir -p "$OUT"
SDL="$(pkg-config --cflags sdl2)"
make -j"$(nproc)" OsirisEdit CFLAGS="$SDL" CXXFLAGS="-std=c++11 $SDL" > "$OUT/build.log" 2>&1 || { tail -n 40 "$OUT/build.log"; exit 1; }
status=0
for size in $SIZES; do
  mkdir -p "$OUT/$size"
  OSIRIS_SCREENSHOT_WAVPAK_ONLY=1 OSIRIS_SCREENSHOT_SIZE="$size" OSIRIS_SCREENSHOTS="$OUT/$size" \
    OSIRIS_SCREENSHOT_BANK="$PWD/banks/ROM A.wav" OSIRIS_EXPORT_DIR="$OUT/$size/export" SDL_AUDIODRIVER=dummy \
    timeout 600 xvfb-run -a -s "-screen 0 1920x1200x24" ./OsirisEdit > "$OUT/$size/run.log" 2>&1 || true
  rm -rf "$OUT/$size/export" "$OUT/$size/audio"
  result=$(grep -E "^RESULT" "$OUT/$size/wavpak-gui-report.txt" 2>/dev/null || echo "RESULT: no report")
  echo "$size: $result"
  case "$result" in *PASS*) ;; *) status=1; tail -n 30 "$OUT/$size/run.log" ;; esac
done
exit $status
