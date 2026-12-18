# Pi occupancy path test

Use a synthetic occupancy value to check the Pi → Sonata → enterprise path before connecting inference. Unit 1, function 3, holding register 0 contains either 0 (clear) or 1 (occupied). The policy permits only a single read of register 0. This test checks address selection and forwarding. It does not establish that Sonata rejects an out-of-range response value.

## Pi host

From a checkout containing this change, build the existing demo image. In the Pi host shell, run:

```sh
docker build -t cn-occupancy -f src/cds_demo/Dockerfile.demo src/cds_demo
serve_occupancy() {
  docker run --rm --name cn-occupancy -p 192.168.10.12:502:1502/tcp cn-occupancy \
    python simulated_ot_server.py --bind 0.0.0.0 --port 1502 --occupancy "$1"
}
serve_occupancy 0
```

Leave this running in the foreground. The container listens on 1502 and Docker publishes port 502 on the Pi's OT address.

## Sonata build host

Use the existing HTTPS demo credentials and the CHERIoT toolchain. From the repository root:

```sh
xmake config --sdk=/cheriot-tools/ --board=sonata \
  --gateway-modbus-tcp=n --gateway-modbus-tcp-proxy=n --gateway-read-only=n \
  --gateway-tls-credentials=/tmp/sonata-demo-tls/credentials.h \
  --gateway-enterprise-ipv4=192.168.1.248 --gateway-ot-ipv4=192.168.10.248 \
  --gateway-ot-host=192.168.10.12 --gateway-ot-unit=1 \
  --gateway-policy=src/cds_demo/policies/occupancy.toml
xmake
xmake run
```

## Enterprise client

Use the same client certificate and key enrolled in Sonata. In the Mac shell:

```sh
tls=/tmp/sonata-demo-tls
gateway_read() {
  curl --silent --show-error --fail --max-time 10 --http1.1 \
    --cacert "$tls/cert.pem" --cert "$tls/client-cert.pem" --key "$tls/client-key.pem" \
    --resolve sonata.test:443:192.168.1.248 -H 'Content-Type: application/octet-stream' \
    --data-binary @- https://sonata.test/modbus
}
printf '\003\000\000\000\001' | gateway_read | od -An -tx1
```

Expect `03 02 00 00`. On the Pi, press Ctrl-C and run `serve_occupancy 1`. Repeat the same Mac read and expect `03 02 00 01`. The change confirms the value came from the Pi. If the Pi server is stopped, the read should fail instead of returning either occupancy value.

Finally request register 1, which exists on the Pi but is outside the gateway policy:

```sh
printf '\003\000\001\000\001' | gateway_read
```

Expect curl to report HTTP 403. A timeout or TLS error is a connectivity or credential failure and does not count as a policy denial.
