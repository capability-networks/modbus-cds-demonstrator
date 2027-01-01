#!/bin/sh
set -eu
cd "$(dirname "$0")/../../../.."
proof=src/cds/proofs/enforcement
check()
{
    harness=$1
    shift
    echo "Checking enforcement/$harness"
    cbmc --cpp11 --bounds-check --pointer-check --unwind 126 --unwinding-assertions \
        -I "$proof/shim" -I src/cds -I src/modbus -I third_party/github.com/stephane/libmodbus/src \
        src/cds/policy_enforcement.cc "$proof/$harness.cpp" "$@"
}

for harness in admission dispatch return_code; do
    check "$harness" "$@"
done
check holding_reply -DGATEWAY_POLICY_TABLE src/cds/policy_decision.cc "$@"
