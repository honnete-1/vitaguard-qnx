#!/bin/sh
# run_scenarios.sh - run the three demo scenarios one after another.
# Usage (from the folder that contains scenarios/):
#   sh tools/run_scenarios.sh build/linux/vitaguard        (Linux)
#   sh tools/run_scenarios.sh ./vitaguard                  (inside QNX)
# Each run's CSV is kept as log_<scenario>.csv; events.log collects the reports.
bin="${1:-./vitaguard}"
rm -f events.log
for n in 1_power_cut 2_kill_logger 3_stress_survival; do
    echo "===== scenario $n ====="
    "$bin" < "scenarios/$n.txt"
    cp vitaguard_log.csv "log_$n.csv"
    if command -v awk >/dev/null 2>&1; then
        sh "$(dirname "$0")/check_log.sh" vitaguard_log.csv
    fi
done
