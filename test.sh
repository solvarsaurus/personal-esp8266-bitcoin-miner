#!/bin/sh
# Build and run the host test for the protocol code (needs g++ and OpenSSL).
set -e
cd "$(dirname "$0")"
out="${TMPDIR:-/tmp}/test_stratum.$$"
g++ -std=c++17 -Wall -Wextra -o "$out" test/test_stratum.cpp ESP8266_miner_optimized/stratum.cpp -lcrypto
"$out" && rc=0 || rc=$?
rm -f "$out"
exit $rc
