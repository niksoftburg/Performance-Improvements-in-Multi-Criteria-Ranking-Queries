#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 4
ctest --test-dir build --output-on-failure
result_dir="results/dimensions-$(date +%Y%m%d-%H%M%S)-$$"
for ((i = 1; i <= $#; i++)); do
    if [[ "${!i}" == --help ]]; then
        ./build/skyline_dimensions --help
        exit 0
    fi
    if [[ "${!i}" == --output ]] && ((i < $#)); then
        next=$((i + 1))
        result_dir="${!next}"
    fi
done
./build/skyline_dimensions --output "$result_dir" "$@"
python3 scripts/dimensions_report.py "$result_dir"
printf '\nReport: %s/report.html\n' "$result_dir"
