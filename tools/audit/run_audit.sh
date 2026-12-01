#!/bin/sh
# Reproduces the measurements in docs/wavpak/PROGRESS.md against the generator as it is in this checkout.
# Changes no source file: builds copies of src/generator.cpp with other oversampling lengths under build/audit.
#
#   tools/audit/run_audit.sh [output file]     (default: docs/wavpak/audit-results.txt; the Linux run is kept as audit-results-linux.txt)
#
# Needs: a C++11 compiler, a C compiler, python3 with numpy, and the ext/pffft submodule.
set -e
cd "$(dirname "$0")/../.."
OUT=${1:-docs/wavpak/audit-results.txt}
B=build/audit
mkdir -p "$B"
CXX=${CXX:-c++}
CC=${CC:-cc}
FLAGS="-std=c++11 -O2 -Isrc -Iext"

$CC -O2 -DPFFFT_SIMD_DISABLE -c ext/pffft/pffft.c -o "$B/pffft.o"
$CXX $FLAGS tools/audit/audit.cpp src/generator.cpp src/seeds.cpp src/wtprocess.cpp "$B/pffft.o" -o "$B/audit"

# The generator with its oversampled intermediate length changed (OVER is a constant in src/generator.cpp)
grep -q "const int OVER = 2048;" src/generator.cpp
for n in 2048 8192 16384 65536; do
	sed "s/const int OVER = 2048;/const int OVER = $n;/" src/generator.cpp > "$B/generator_$n.cpp"
	$CXX $FLAGS -Isrc tools/audit/dump_tables.cpp "$B/generator_$n.cpp" src/seeds.cpp src/wtprocess.cpp "$B/pffft.o" -o "$B/dump_$n"
	"$B/dump_$n" "$B/tables_$n.bin"
done

{
	echo "Generator audit: $(git rev-parse --short HEAD) on $(uname -sm), $(date -u +%Y-%m-%dT%H:%MZ)"
	echo "Compiler: $($CXX --version | head -1)"
	echo
	"$B/audit"
	echo
	python3 tools/audit/compare.py "$B"
} > "$OUT"
echo "Wrote $OUT"
