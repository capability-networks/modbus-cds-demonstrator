#!/bin/sh
set -eu

if [ "$#" -lt 4 ] || [ "$#" -gt 5 ]; then
    printf 'Usage: %s ENTERPRISE_IPV4 SERVER_CERT CLIENT_CERT CLIENT_KEY [HTTPS_PORT]\n' "$0" >&2
    exit 2
fi

address=$1
certificate=$2
client_certificate=$3
client_key=$4
port=${5:-443}
base_url="https://sonata.test:$port"
work_dir=$(mktemp -d)
trap 'rm -rf "$work_dir"' EXIT
trap 'exit 1' HUP INT TERM

request() {
    curl --silent --show-error --http1.1 --noproxy '*' \
        --connect-timeout 15 --max-time 30 --cacert "$certificate" \
        --cert "$client_certificate" --key "$client_key" \
        --resolve "sonata.test:$port:$address" \
        --output "$work_dir/response" --write-out '%{http_code}' "$@"
}

expect_status() {
    if [ "$2" != "$3" ]; then
        printf 'FAIL %s: expected HTTP %s, received %s\n' "$1" "$3" "$2" >&2
        exit 1
    fi
}

expect_body() {
    if ! cmp -s "$work_dir/expected" "$work_dir/response"; then
        printf 'FAIL %s: unexpected response bytes\n' "$1" >&2
        od -An -tx1 "$work_dir/response" >&2
        exit 1
    fi
}

if status=$(curl --silent --http1.1 --noproxy '*' \
    --connect-timeout 15 --max-time 30 --cacert "$certificate" \
    --resolve "sonata.test:$port:$address" \
    --output "$work_dir/response" --write-out '%{http_code}' "$base_url/healthz"); then
    printf 'FAIL unauthenticated HTTPS client received HTTP %s\n' "$status" >&2
    exit 1
fi
if [ "$status" != 000 ]; then
    printf 'FAIL unauthenticated HTTPS client received HTTP %s\n' "$status" >&2
    exit 1
fi
printf 'PASS unauthenticated HTTPS client rejected\n'

status=$(request "$base_url/healthz")
expect_status health "$status" 200
printf 'ok\n' > "$work_dir/expected"
expect_body health
printf 'PASS HTTPS health\n'

status=$(printf '\003\000\000\000\002' |
    request --header 'Content-Type: application/octet-stream' \
        --data-binary @- "$base_url/modbus")
expect_status read "$status" 200
printf '\003\004\020\000\020\001' > "$work_dir/expected"
expect_body read
printf 'PASS simulator holding registers 0 and 1\n'

status=$(printf '\003\000\000\000' |
    request --header 'Content-Type: application/octet-stream' \
        --data-binary @- "$base_url/modbus")
expect_status 'truncated read' "$status" 400
printf 'PASS parser rejects a truncated read\n'

check_pdu() {
    label=$1 pdu=$2 expected_status=$3
    status=$(printf '%b' "$pdu" |
        request --header 'Content-Type: application/octet-stream' \
            --data-binary @- "$base_url/modbus")
    expect_status "$label" "$status" "$expected_status"
    if [ "$expected_status" = 200 ]; then
        printf '%b' "$4" > "$work_dir/expected"
        expect_body "$label"
    fi
    printf 'PASS %s\n' "$label"
}

if [ -z "${CDS_SMOKE_PROFILE:-}" ]; then
    check_pdu 'default policy denies register write' '\0006\0000\0017\0020\0040' 403
fi

if [ "${CDS_SMOKE_PROFILE:-}" = read-spaces ]; then
    check_pdu 'coils 0 through 9' '\0001\0000\0000\0000\0012' 200 '\0001\0002\0125\0001'
    check_pdu 'discrete inputs 12 through 15' '\0002\0000\0014\0000\0004' 200 '\0002\0001\0012'
    check_pdu 'input registers 0 and 1' '\0004\0000\0000\0000\0002' 200 '\0004\0004\0040\0000\0040\0001'
    check_pdu 'discrete input 0 denied' '\0002\0000\0000\0000\0001' 403
    check_pdu 'input register range exceeds policy' '\0004\0000\0003\0000\0002' 403
    check_pdu 'zero-length coil read' '\0001\0000\0000\0000\0000' 400
fi

if [ "${CDS_SMOKE_PROFILE:-}" = controlled-writes ]; then
    check_pdu 'single register write allowed' '\0006\0000\0017\0020\0017' 200 '\0006\0000\0017\0020\0017'
    check_pdu 'register value outside bounds denied' '\0006\0000\0017\0021\0000' 403
    check_pdu 'single register unchanged' '\0003\0000\0017\0000\0001' 200 '\0003\0002\0020\0017'

    check_pdu 'multiple registers write allowed' '\0020\0000\0014\0000\0002\0004\0020\0014\0020\0015' 200 '\0020\0000\0014\0000\0002'
    check_pdu 'mixed register values denied' '\0020\0000\0014\0000\0002\0004\0020\0000\0021\0000' 403
    check_pdu 'neither register changed' '\0003\0000\0014\0000\0002' 200 '\0003\0004\0020\0014\0020\0015'

    check_pdu 'turning coil off allowed' '\0005\0000\0000\0000\0000' 200 '\0005\0000\0000\0000\0000'
    check_pdu 'turning coil on denied' '\0005\0000\0000\0377\0000' 403
    check_pdu 'single coil stays off' '\0001\0000\0000\0000\0001' 200 '\0001\0001\0000'
    check_pdu 'invalid single coil encoding' '\0005\0000\0000\0000\0001' 400

    check_pdu 'turning two coils on allowed' '\0017\0000\0010\0000\0002\0001\0003' 200 '\0017\0000\0010\0000\0002'
    check_pdu 'mixed coil values denied' '\0017\0000\0010\0000\0002\0001\0002' 403
    check_pdu 'both coils stay on' '\0001\0000\0010\0000\0002' 200 '\0001\0001\0003'
    check_pdu 'nonzero coil padding rejected' '\0017\0000\0010\0000\0002\0001\0203' 400
fi
