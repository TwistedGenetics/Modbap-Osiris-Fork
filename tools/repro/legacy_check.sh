#!/bin/sh
# Generator version 1 regression check (independent review response 02, D1).
#
# Compiles the generator exactly as it was at build 11 (commit 87e70ad, taken from git) and the current generator, both
# with the same compiler and flags on this machine, generates the version 1 fixture set (tools/repro/repro_tables.cpp)
# with each, and requires the outputs to be byte-identical. Because both sides are built here, the check holds on any
# platform, including ones whose version 1 output differs from other platforms' (finding OS-014).
#
#   tools/repro/legacy_check.sh [output folder]      (default: build/repro)
#   REPRO_FLAGS="-O3 -ffast-math -fno-finite-math-only" tools/repro/legacy_check.sh build/repro-app
#                                                     (the app's own optimisation flags, from the Makefile)
#
# Needs git history containing 87e70ad (a full clone, or fetch-depth: 0 in CI).
set -e
cd "$(dirname "$0")/../.."
OUT=${1:-build/repro}
LEGACY=87e70ad
CXX=${CXX:-c++}
CC=${CC:-cc}
FLAGS="-std=c++11 ${REPRO_FLAGS:--O2}"
mkdir -p "$OUT/legacy-src"

for f in generator.cpp generator.hpp wtprocess.cpp wtprocess.hpp; do
	git show "$LEGACY:src/$f" > "$OUT/legacy-src/$f"
done

$CC ${REPRO_FLAGS:--O2} -DPFFFT_SIMD_DISABLE -c ext/pffft/pffft.c -o "$OUT/pffft.o"
$CXX $FLAGS -DREPRO_LEGACY_API -I"$OUT/legacy-src" -Iext tools/repro/repro_tables.cpp \
	"$OUT/legacy-src/generator.cpp" "$OUT/legacy-src/wtprocess.cpp" "$OUT/pffft.o" -o "$OUT/repro_legacy"
$CXX $FLAGS -Isrc -Iext tools/repro/repro_tables.cpp src/generator.cpp src/seeds.cpp src/wtprocess.cpp \
	src/snapshot.cpp src/mutation.cpp src/wavpak.cpp src/quality.cpp \
	"$OUT/pffft.o" -o "$OUT/repro_current"

"$OUT/repro_legacy" v1 "$OUT/v1_legacy.bin" "$OUT/v1_legacy.txt"
"$OUT/repro_current" v1 "$OUT/v1_current.bin" "$OUT/v1_current.txt"
"$OUT/repro_current" v2 "$OUT/v2.bin" "$OUT/v2.txt"
# Version 2 is repeatable within this build
"$OUT/repro_current" v2 "$OUT/v2_again.bin" "$OUT/v2_again.txt"

cmp "$OUT/v2.bin" "$OUT/v2_again.bin"
if cmp -s "$OUT/v1_legacy.bin" "$OUT/v1_current.bin" && cmp -s "$OUT/v1_legacy.txt" "$OUT/v1_current.txt"; then
	echo "Version 1 output is byte-identical to build 11 ($LEGACY) on $(uname -sm), flags ${REPRO_FLAGS:--O2}: $(wc -l < "$OUT/v1_current.txt" | tr -d ' ') tables"
elif [ -n "$REPRO_V1_REPORT_ONLY" ]; then
	# Under value-changing flags (-ffast-math) the compiler may round the same source differently once the code around
	# it changes; measured and reported, not required (see docs/wavpak/ALGORITHMS.md section 11)
	echo "Version 1 output differs from build 11 ($LEGACY) on $(uname -sm), flags ${REPRO_FLAGS:--O2} (reported only)"
else
	echo "Version 1 output differs from build 11 ($LEGACY) on $(uname -sm), flags ${REPRO_FLAGS:--O2}"
	exit 1
fi
echo "Version 2 output is repeatable: $(wc -l < "$OUT/v2.txt" | tr -d ' ') tables"
