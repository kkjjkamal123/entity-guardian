#!/bin/sh
# Same scenario under all four policies. Copy /tmp/g_*.csv to the host and run host/plot.py.
cd "$(dirname "$0")" || exit 1
for m in baseline fixed smart signal; do
    ./run_demo.sh "$m" "${1:-80}" | tee "${OUT:-/tmp}/summary_$m.txt"
    sleep 3
done
