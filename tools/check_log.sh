#!/bin/sh
# check_log.sh - prove that no audit row is missing from vitaguard_log.csv.
# Rows carry a sequence number (1, 2, 3 ...). Any gap or duplicate is reported.
# Usage: sh tools/check_log.sh [vitaguard_log.csv]
f="${1:-vitaguard_log.csv}"
awk -F, 'NR > 1 {
            if ($1 != prev + 1) { print "PROBLEM: row " prev " is followed by row " $1; bad = 1 }
            prev = $1
         }
         END {
            print "rows:", NR - 1, " first seq: 1  last seq:", prev
            if (!bad) print "OK: no missing or duplicate rows"
            exit bad
         }' "$f"
