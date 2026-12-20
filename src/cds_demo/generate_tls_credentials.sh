#!/bin/sh
set -eu

if [ "$#" -ne 1 ] || [ -z "$1" ]; then
    printf 'Usage: %s NEW_OUTPUT_DIRECTORY\n' "$0" >&2
    exit 2
fi

script_dir=$(CDPATH= cd "$(dirname "$0")" && pwd)
case $1 in
    /*) output_dir=$1 ;;
    *) output_dir=$PWD/$1 ;;
esac

umask 077
mkdir "$output_dir"

openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 \
    -sha256 -nodes -days 30 \
    -subj '/CN=sonata.test' \
    -addext 'subjectAltName=DNS:sonata.test' \
    -keyout "$output_dir/key.pem" -out "$output_dir/cert.pem"

openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 \
    -sha256 -nodes -days 30 \
    -subj '/CN=sonata-demo-client' \
    -addext 'keyUsage=critical,digitalSignature' \
    -addext 'extendedKeyUsage=clientAuth' \
    -keyout "$output_dir/client-key.pem" -out "$output_dir/client-cert.pem"

python3 "$script_dir/../cds/tls_credentials.py" \
    "$output_dir/cert.pem" "$output_dir/key.pem" \
    "$output_dir/client-cert.pem" "$output_dir/client-key.pem" \
    "$output_dir/credentials.h"

printf 'Created server and client certificates, keys, and credentials.h in %s\n' "$output_dir"
