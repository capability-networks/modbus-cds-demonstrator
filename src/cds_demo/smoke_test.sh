#!/bin/sh
set -eu

if [ "$#" -lt 2 ] || [ "$#" -gt 3 ]; then
    printf 'Usage: %s ENTERPRISE_IPV4 CA_CERT [HTTPS_PORT]\n' "$0" >&2
    exit 2
fi

address=$1
certificate=$2
port=${3:-443}
base_url="https://sonata.test:$port"
work_dir=$(mktemp -d)
trap 'rm -rf "$work_dir"' EXIT
trap 'exit 1' HUP INT TERM

request() {
    curl --silent --show-error --http1.1 --noproxy '*' \
        --connect-timeout 5 --max-time 15 --cacert "$certificate" \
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

if [ "${CDS_SMOKE_PROFILE:-}" = read-spaces ]; then
    check_read() {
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

    check_read 'coils 0 through 9' '\0001\0000\0000\0000\0012' 200 '\0001\0002\0125\0001'
    check_read 'discrete inputs 12 through 15' '\0002\0000\0014\0000\0004' 200 '\0002\0001\0012'
    check_read 'input registers 0 and 1' '\0004\0000\0000\0000\0002' 200 '\0004\0004\0040\0000\0040\0001'
    check_read 'discrete input 0 denied' '\0002\0000\0000\0000\0001' 403
    check_read 'input register range exceeds policy' '\0004\0000\0003\0000\0002' 403
    check_read 'zero-length coil read' '\0001\0000\0000\0000\0000' 400
fi
