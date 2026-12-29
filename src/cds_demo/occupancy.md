# Pi occupancy demo

## Run the live demo

On the Pi, use the existing arm64 detector image containing OpenCV, TFLite,
the USB Coral runtime and the SSD model under `/demo`. The default image tag
is `cn-occupany`; export `DETECTOR_IMAGE` if yours differs. Stop the previous
standalone detector and occupancy server to free the camera, Coral and port
502. From the repository root:

```sh
docker compose -f src/cds_demo/compose.occupancy.yaml up --build
```

The detector logs headcount locally and publishes one bit per successful
frame to a shared volume. The Modbus service exposes this zero-based register
map at unit 1:

| Holding register | Meaning | Access |
| --- | --- | --- |
| 0 | Occupancy (`0` clear, `1` occupied) | Read only |
| 1 | Minimum person-detection confidence, in thousandths (`500` = 50.0%) | Read and write, 0–1000 |

The threshold starts at 500. A missing occupancy sample or one older than five
seconds produces a Modbus exception, which the gateway reports as HTTP 503: the
device answered, so the failure is not the gateway's. The detector reads the
configured threshold for each frame, tolerates two seconds of unreadable frames
before giving up, and Compose restarts it if it exits. Only the Modbus service
needs an OT network connection; it and the detector share the state volume.

Use the same occupancy-policy firmware and Mac credentials as the path test
below. In the Mac terminal, define `gateway_read` from **Enterprise client**,
then run:

```sh
while true; do
  result=$(printf '\003\000\000\000\001' | gateway_read | od -An -tx1 | tr -d '[:space:]')
  case "$result" in
    03020001) echo "Person detected" ;;
    03020000) echo "Clear" ;;
    *) echo "Data unavailable" ;;
  esac
  sleep 1
done
```

Step into and out of the camera view. Covering the lens still provides valid
frames; to demonstrate a sensor outage, stop the detector from another Pi
shell with `docker compose -f src/cds_demo/compose.occupancy.yaml stop detector`.
The Mac should report unavailable within five seconds plus polling time.
Use `start detector` to resume. The restart policy only revives a detector
that exits on its own, so an explicitly stopped one stays stopped. To finish,
press Ctrl-C in the Mac and Pi terminals and run
`docker compose -f src/cds_demo/compose.occupancy.yaml down -v`
on the Pi to remove the demo containers and their latest sample.

## Synthetic path test

Use a synthetic occupancy value to check the Pi → Sonata → enterprise path before connecting inference. Unit 1, function 3, holding register 0 contains either 0 (clear) or 1 (occupied). The policy allows reads of registers 0–1 and a single-register write to register 1 only when its value is 0–1000. The occupancy profile’s `[release.holding_registers]` section defaults to deny. For each reply value the gateway looks up its register address: register 0 permits 0–1, and register 1 permits 0–1000. If any value falls outside its range or has no rule, the gateway withholds the whole reply. Profiles without this section retain default-allow release. Write acknowledgements and device errors keep their existing behaviour.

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

The Rust policy build needs a host C linker. In the Ubuntu CHERIoT build container, check `cc --version`. If `cc` is missing, install it with `sudo apt-get update && sudo apt-get install -y build-essential` (omit `sudo` if running as root).

Use the existing HTTPS demo credentials and the CHERIoT toolchain. From the repository root:

```sh
xmake config --sdk=/cheriot-tools/ --board=sonata \
  --rc=/cheriot-tools/bin/rustc \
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

### Demonstrate a withheld reply

The synthetic server sets confidence to 600. With `serve_occupancy 1`, read both registers:

```sh
printf '\003\000\000\000\002' | gateway_read | od -An -tx1
```

Expect `03 04 00 01 02 58` (occupied, 600). Restart the synthetic server with `serve_occupancy 7` to return a valid Modbus register containing a headcount. Repeat both the single-register and two-register reads. For both, curl reports HTTP 403 and emits no register values. The pair `[7, 600]` is withheld in full. The native Modbus proxy built with the same occupancy policy returns exception PDU `83 02` for these denied reads. Restart with `serve_occupancy 0` to restore the normal response.

## Change the detector threshold

With the live Compose demo running, use function 6 to set the minimum
confidence to 75.0% (`750`, or `0x02ee`) through Sonata:

```sh
printf '\006\000\001\002\356' | gateway_read | od -An -tx1
```

The gateway should return the echoed write PDU `06 00 01 02 ee`. Read
register 1 to confirm the configured value:

```sh
printf '\003\000\001\000\001' | gateway_read | od -An -tx1
```

Expect `03 02 02 ee`. The detector log reports the active threshold when it
changes. The gateway policy allows only writes to register 1 with values from
0 through 1000. A write of 1001 should be denied by the gateway with HTTP 403;
writes to register 0 or any other register are also denied.

Finally request register 2, which exists on the synthetic Pi server but is
outside the gateway policy:

```sh
printf '\003\000\002\000\001' | gateway_read
```

Expect curl to report HTTP 403. A timeout or TLS error is a connectivity or credential failure and does not count as a policy denial.
