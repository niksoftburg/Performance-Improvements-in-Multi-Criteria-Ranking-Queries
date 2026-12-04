#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 4
ctest --test-dir build --output-on-failure
result_dir="results/demo-$(date +%Y%m%d-%H%M%S)-$$"
for ((i = 1; i <= $#; i++)); do
    if [[ "${!i}" == --help ]]; then
        ./build/multicriteria --help
        exit 0
    fi
    if [[ "${!i}" == --output ]] && ((i < $#)); then
        next=$((i + 1))
        result_dir="${!next}"
    fi
done
./build/multicriteria --output "$result_dir" "$@"
python3 scripts/report.py "$result_dir"
printf '\nReport: %s/report.html\n' "$result_dir"
