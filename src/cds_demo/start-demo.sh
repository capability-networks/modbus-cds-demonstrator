#!/bin/sh
set -eu

usage() {
    printf 'Usage: %s {up|check|down} INTERFACE [SONATA_CERT]\n' "$0"
}

fail() {
    printf '%s\n' "$*" >&2
    exit 1
}

case ${1:-} in
    -h|--help) usage; exit 0 ;;
    up|check|down) action=$1 ;;
    *) usage >&2; exit 2 ;;
esac
[ "$#" -ge 2 ] && [ "$#" -le 3 ] || { usage >&2; exit 2; }

[ "$(uname -s)" = Linux ] || fail "Run this on a Linux host with Docker Engine and the Sonata Ethernet link."
CDS_INTERFACE=$2
case $CDS_INTERFACE in
    ''|*[!a-zA-Z0-9_-]*) fail "Specify the physical Ethernet interface, for example enp3s0." ;;
esac
[ "${#CDS_INTERFACE}" -le 11 ] || fail "The interface name must leave room for the .100 and .200 VLAN suffixes."
if [ "$action" = up ]; then
    [ -e "/sys/class/net/$CDS_INTERFACE/device" ] || fail "Ethernet device $CDS_INTERFACE was not found."
fi

cert=${3:-${SONATA_CERT:-/tmp/sonata-demo-tls/cert.pem}}
case $cert in
    /*) CDS_CERT=$cert ;;
    *) CDS_CERT=$PWD/$cert ;;
esac
CDS_CLIENT_CERT=${CDS_CLIENT_CERT:-$(dirname "$CDS_CERT")/client-cert.pem}
CDS_CLIENT_KEY=${CDS_CLIENT_KEY:-$(dirname "$CDS_CERT")/client-key.pem}
export CDS_INTERFACE CDS_CERT CDS_CLIENT_CERT CDS_CLIENT_KEY

script_dir=$(CDPATH= cd "$(dirname "$0")" && pwd)
compose() {
    docker compose --file "$script_dir/docker-compose.yaml" "$@"
}
docker compose version >/dev/null || fail "Docker Compose v2 is required."

case $action in
    up)
        [ -f "$CDS_CERT" ] || fail "Certificate not found at $CDS_CERT. Use the cert.pem from the Sonata firmware build."
        [ -f "$CDS_CLIENT_CERT" ] || fail "Client certificate not found at $CDS_CLIENT_CERT."
        [ -f "$CDS_CLIENT_KEY" ] || fail "Client key not found at $CDS_CLIENT_KEY."
        compose up --build --wait --wait-timeout 60
        printf 'Open http://127.0.0.1:%s\n' "${CDS_WEB_PORT:-8080}"
        ;;
    check)
        compose exec -T web python - <<'PY'
import ssl
from modbus_web_client import read_gateway, read_ot

context = ssl.create_default_context(cafile="/demo/sonata-cert.pem")
context.load_cert_chain("/demo/client-cert.pem", "/demo/client-key.pem")
direct = read_ot("192.168.10.11", 502, 1, 0, 1)
via_gateway = read_gateway("192.168.1.248", context, 0, 1)
if direct != via_gateway:
    raise SystemExit(f"Register 0 mismatch: direct={direct}, gateway={via_gateway}")
print(f"PASS holding register 0 via direct OT and Sonata HTTPS: {via_gateway[0]:#06x}")
PY
        ;;
    down)
        compose down
        ;;
esac
