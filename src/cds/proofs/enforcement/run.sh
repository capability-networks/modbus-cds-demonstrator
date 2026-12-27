#!/bin/sh
set -eu
cd "$(dirname "$0")/../../../.."
proof=src/cds/proofs/enforcement
for harness in admission dispatch return_code; do
    echo "Checking enforcement/$harness"
    cbmc --cpp11 --bounds-check --pointer-check --unwind 126 --unwinding-assertions \
        -I "$proof/shim" -I src/cds -I src/modbus -I third_party/github.com/stephane/libmodbus/src \
        src/cds/policy_enforcement.cc "$proof/$harness.cpp" "$@"
done
