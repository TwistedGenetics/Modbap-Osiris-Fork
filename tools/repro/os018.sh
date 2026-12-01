#!/bin/bash
# OS-018 (review response 05, M3-5): how the build configuration of the DSP translation units affects the generator.
#
#   tools/repro/os018.sh [output folder]        (default build/os018; uses $CXX and $CC like legacy_check.sh)
#
# Configurations:
#   O2        -O2: the strict reference the fixtures use
#   app       -O3 -ffast-math -fno-finite-math-only: the app's own flags (Makefile)
#   noassoc   the app's flags with -fno-associative-math (fast-math without reordering sums)
#   strictO3  -O3 without fast-math
# Measured for each: version 1 against build 11 built the same way (legacy compatibility, every recipe; Bell is
# OS-018), version 1 against the O2 reference, version 2 (including source mutation and whole packs) and vintage
# against the O2 reference, generation time, and pffft accuracy. The report is written to <folder>/report.txt.
set -euo pipefail
cd "$(dirname "$0")/../.."
OUT=${1:-build/os018}
mkdir -p "$OUT"
PY=${PYTHON:-python3}
# (a function rather than an associative array: macOS still ships bash 3.2)
flags() {
	case "$1" in
	O2) echo "-O2" ;;
	app) echo "-O3 -ffast-math -fno-finite-math-only" ;;
	noassoc) echo "-O3 -ffast-math -fno-finite-math-only -fno-associative-math" ;;
	strictO3) echo "-O3" ;;
	esac
}
ORDER="O2 app noassoc strictO3"
REPORT="$OUT/report.txt"
{
	echo "OS-018 build configuration study on $(uname -sm), $(${CXX:-c++} --version | head -1)"
	echo
} > "$REPORT"
for c in $ORDER; do
	REPRO_V1_REPORT_ONLY=1 REPRO_FLAGS="$(flags $c)" tools/repro/legacy_check.sh "$OUT/$c" > "$OUT/$c.log" 2>&1
	${CXX:-c++} -std=c++11 $(flags $c) -Isrc -Iext tools/repro/timing.cpp src/generator.cpp src/seeds.cpp \
		src/wtprocess.cpp "$OUT/$c/pffft.o" -o "$OUT/$c/timing"
	${CXX:-c++} -std=c++11 $(flags $c) -Iext tools/repro/fft_accuracy.cpp "$OUT/$c/pffft.o" -o "$OUT/$c/fft_accuracy"
done
for c in $ORDER; do
	{
		echo "== $c: $(flags $c) =="
		grep -E "byte-identical|differs" "$OUT/$c.log" | sed 's/^/  /'
		echo "  Version 1 against build 11 built the same way (recipes that differ; all others identical):"
		$PY tools/repro/compare_repro.py --label-a=build11 --label-b=current "$OUT/$c/v1_legacy.bin" "$OUT/$c/v1_legacy.txt" \
			"$OUT/$c/v1_current.bin" "$OUT/$c/v1_current.txt" | awk '/^total/ {print "    " $0; next} $2 ~ /^[0-9]+$/ && $2 != $3 {print "    " $0}'
		if [ "$c" != O2 ]; then
			echo "  Version 1 against the O2 reference (the same source; how far these flags move version 1):"
			$PY tools/repro/compare_repro.py --label-a=O2 --label-b="$c" "$OUT/O2/v1_current.bin" "$OUT/O2/v1_current.txt" \
				"$OUT/$c/v1_current.bin" "$OUT/$c/v1_current.txt" | grep -E "^total" | sed 's/^/    /'
			echo "  Version 2 against the O2 reference (clean tables must be within +-1 step):"
			$PY tools/repro/compare_repro.py --label-a=O2 --label-b="$c" --target-lsb 1 --explain-vintage 12 \
				"$OUT/O2/v2.bin" "$OUT/O2/v2.txt" "$OUT/$c/v2.bin" "$OUT/$c/v2.txt" \
				| grep -E "^total|^Mutation|^Pack|^SourcePack|Vintage diff|clean tables|vintage tables|OS-019|TARGET" \
				| sed 's/^/    /' || true
		fi
		echo "  Generation time:"
		"$OUT/$c/timing" | tail -2 | sed 's/^/    /'
		echo "  FFT:"
		"$OUT/$c/fft_accuracy" | sed 's/^/    /'
		echo
	} >> "$REPORT"
done
cat "$REPORT"
