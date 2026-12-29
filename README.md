[![CHERIoT CI Build](https://github.com/capability-networks/modbus-cds-demostrator/actions/workflows/build.yml/badge.svg)](https://github.com/capability-networks/modbus-cds-demostrator/actions/workflows/build.yml)

# Modbus Cross-Domain Gateway Demonstrator

This project demonstrates a compartmentalised gateway between an enterprise network and an operational technology (OT) network. It runs on CHERIoT and targets the lowRISC Sonata board.

An enterprise client sends a Modbus protocol data unit (PDU) over HTTPS. The gateway parses the PDU, asks a separate policy compartment whether to allow the operation, and passes approved requests to the OT endpoint. The gateway returns the resulting Modbus PDU over HTTPS.

For a live webcam → Coral → Modbus → Sonata demonstration, see the [Pi occupancy demo](src/cds_demo/occupancy.md).

## Demo scope

This is a lab demonstrator of a compartmentalised Modbus gateway on CHERIoT and
Sonata One. In the tested setup, an enterprise client reads holding registers
from a PyModbus server on the OT VLAN. The default gateway policy permits
holding-register reads and rejects writes with HTTP 403. To demonstrate
controlled writes, select a TOML policy with explicit write rules. Run the
demonstrator on an isolated lab network.

## Architecture

```text
Enterprise client ── HTTPS ──> Ingress
                                 │
                                 ▼
                           Modbus parser
                                 │
                                 ▼
                         Policy enforcement <──> Policy decision
                                 │
                                 ▼
                             OT endpoint
                     ┌───────────┴───────────┐
              Simulated registers     Modbus TCP egress
                                             │
                                             ▼
                                       OT device
```

The parser validates the request format and extracts the operation. Policy enforcement receives the parsed operation and calls the policy decision compartment before invoking the OT endpoint. The default policy permits holding-register reads only. A selected TOML policy can grant specific writes.

On Sonata, the enterprise and OT network stacks run in separate compartments. They share one physical Ethernet controller through a VLAN-aware driver. The driver is part of the trusted path for both networks. The demo uses tagged VLAN **200** for enterprise traffic and tagged VLAN **100** for OT traffic.

## Build and run on Sonata

Use the CHERIoT development toolchain with xmake, Python 3, and OpenSSL. From the repository root, generate a test certificate and build the HTTPS-enabled gateway:

```sh
sh src/cds_demo/generate_tls_credentials.sh /tmp/sonata-demo-tls
xmake config --sdk=/cheriot-tools/ --board=sonata \
  --gateway-tls-credentials=/tmp/sonata-demo-tls/credentials.h
xmake
xmake run
```

The credential script expects a new output directory. It creates a self-signed
server certificate for `sonata.test`, a P-256 client certificate and key, and a
private firmware credentials header. The HTTPS image pins the client public key
and requires its TLS proof of possession before processing any HTTP request.
Use the matching `client-cert.pem` and `client-key.pem` on the client. The pin
enrols one client for this lab image; changing or revoking it requires a new
firmware build. Certificate expiry is not checked by this key pinning scheme.
Keep the generated files out of version control. The HTTPS firmware embeds the
server private key, so treat its build outputs and flash images as sensitive.
Do not publish firmware built with demo credentials, and use fresh credentials
for each isolated demo. Keep `client-key.pem` private on the enterprise client.
The root `.gitignore` excludes the normal build directories and UF2 images;
check `git status` before staging files.

On Sonata builds, startup draws the Capability Networks gateway mark and
stacked company name on the board's LCD and prints a matching ASCII mark on
the UART console. The logo artwork is in
[`src/cds_demo/assets/capability-networks-logo-stacked-words.svg`](src/cds_demo/assets/capability-networks-logo-stacked-words.svg).

On Sonata, user LED 0 pulses once per second. Green LEDs 1 and 4 stay on while
the enterprise and OT stacks respectively report IPv4 up. User LED 3 pulses
for about 200 ms after a successful external Modbus read or write reply.
Repeated replies extend the pulse. Red user LED 2 lights on an OT connection
failure, timeout, or malformed reply and clears on the next successful external
read or write. A device exception leaves the indicator in its previous state.
Green user LED 6 lights when enterprise IPv4 is up and the HTTPS listener is open. The RGB LEDs show read and write policy
decisions independently.

This authentication applies to the HTTPS image. The separate Modbus TCP proxy
image accepts unauthenticated Modbus TCP and must remain isolated to its lab
network. The HTTPS image still uses TLS 1.2 and a P-256 server key; it does not
provide post-quantum transport or authentication.

Configure the Ethernet link to carry both demo VLANs as tagged traffic. With `--gateway-ot-host` omitted, the gateway uses an on-board simulation with 16 holding registers. To use a device or simulator on the OT VLAN, add `--gateway-ot-host=<host>` when configuring the build. The gateway connects on TCP port 502 and defaults to Modbus unit ID 1. Set `--gateway-ot-unit=<id>` to override it.

For a direct Mac-to-Sonata link without DHCP, add these options to the same
xmake configuration:

```sh
--gateway-enterprise-ipv4=192.168.1.248 --gateway-ot-ipv4=192.168.10.248
```

These set the board's own addresses. Each static endpoint uses a /24 mask
and reaches peers directly on its VLAN. DHCP stays enabled on any endpoint
whose static address is omitted. With the example addresses, configure the
Mac as `192.168.1.10/24` on VLAN 200 and `192.168.10.11/24` on VLAN 100.
For PyModbus, keep `--gateway-ot-host=192.168.10.11` as the remote server
address. Use an IPv4 literal for the OT host with this static setup.

For UART diagnostics, add `--gateway-network-trace=y` to the xmake
configuration and rebuild. This traces received Ethernet frames, VLAN handling,
and decisions in both firewalls. The option defaults to off. The TCP/IP startup
and IPv4 address messages are available with either setting.

### UART event log

Sonata builds enable the queued event log by default. On the HTTPS gateway,
follow a read or write using its `req` number across the policy decision,
external Modbus result, and selected HTTP response. `req=0` denotes a
record without request correlation. Timestamps are milliseconds from the board cycle counter
(modulo 2³²). OT duration includes the connection and transaction.

```text
ms=9230       level=INFO  tid=9     src=policy_decision          req=7          event=allow fc=3 reg=0 qty=1
ms=9244       level=INFO  tid=9     src=modbus_shim              req=7          event=ot_complete status=0 elapsed_ms=14 src_port=32514 mb_tid=1
ms=9245       level=INFO  tid=9     src=https_ingress            req=7          event=http_response status=200
```

For an external OT device, match `src_port` to the gateway's ephemeral TCP
port in the capture and `mb_tid` to the Modbus/TCP transaction identifier.
For example, `tcpdump -nn -r ot.pcap 'tcp port 32514 and tcp port 502'`
selects both directions of that connection. A failed transaction also reports
the stage (`setup`, `connect`, `send`, `receive_header`, `receive_body` or
`validate_reply`), the bytes accepted by the local TCP send API and the
bytes delivered to libmodbus. For example:

```text
event=ot_complete status=-110 elapsed_ms=501 src_port=32514 mb_tid=1 stage=receive_header tx_bytes=12 rx_bytes=0
```

Here the gateway submitted a 12-byte request and libmodbus received no reply
bytes before timeout. The Pi capture can still show that it sent a response.
A zero port means the local endpoint was unavailable (for example, connect
failed). A zero transaction ID means this gateway had yet to build its request.

Each record starts with the same six space-separated fields in order:
`ms`, `level`, `tid`, `src`, `req`, and `event`. Padding between fields aligns the columns. Treat runs of spaces as a single separator
outside quoted values. Event-specific fields follow.
Identifiers and numbers are bare tokens. Free-text values such as `msg` and
`function` are double-quoted, with JSON string escaping (non-ASCII bytes
are escaped individually). To skip the banner, select lines beginning with
`ms=`.

To add the originating thread name and configured base priority, pipe a
capture through the decoder with the linker report for the flashed image:

```sh
python3 src/cds_demo/annotate_uart.py build/cheriot/cheriot/release/modbus_cds_demo.json < uart.log
```

For packet correlation, run the decoder on the capture host with the live UART
as input. Set `UART_PORT` to the serial device already configured for Sonata
and close any serial terminal reading it.

```sh
python3 src/cds_demo/annotate_uart.py --timestamp < "$UART_PORT" | tee gateway-uart.log
```

Each event gains a field such as `host_utc=2026-12-18T15:05:17.934223Z`.
Optionally pass the linker report to include thread metadata. Display the
packet capture in UTC and synchronise the hosts' clocks if capturing on a
different machine. This timestamp records when the decoder reads a complete
line. Queueing, UART transmission and host buffering can delay it relative to
the network event. Use the board's `ms` for firmware timing. Applying
`--timestamp` during replay records the replay time.

The lowest-priority writer polls a 64-record queue approximately every
20 ms when idle. Four slots are reserved for warnings. Under sustained
load the writer emits a WARN record with the number dropped. SDK diagnostics,
including LCD startup, network lifecycle and optional packet traces, use the
same metadata with `DEBUG` severity and a readable `msg` field. SDK failures
use `ERROR`. These diagnostics write synchronously, so enabling packet traces
can affect network timing. The Cap Net startup banner remains plain ASCII.
For timing comparisons, configure with
`--gateway-event-log=n` and rebuild.

## Try a request

Set `ENTERPRISE_IP` to the board’s address on VLAN 200. First check HTTPS connectivity:

```sh
curl --http1.1 --cacert /tmp/sonata-demo-tls/cert.pem \
  --cert /tmp/sonata-demo-tls/client-cert.pem \
  --key /tmp/sonata-demo-tls/client-key.pem \
  --resolve "sonata.test:443:$ENTERPRISE_IP" \
  https://sonata.test/healthz
```

Then read two holding registers starting at address 0. The request body is a raw Modbus PDU, beginning with function code `0x03`.

```sh
printf '\003\000\000\000\002' |
  curl --fail --silent --show-error --http1.1 \
    --cacert /tmp/sonata-demo-tls/cert.pem \
    --cert /tmp/sonata-demo-tls/client-cert.pem \
    --key /tmp/sonata-demo-tls/client-key.pem \
    --resolve "sonata.test:443:$ENTERPRISE_IP" \
    -H 'Content-Type: application/octet-stream' \
    --data-binary @- https://sonata.test/modbus |
  od -An -tx1
```

With the on-board simulator in its initial state, the response is `03 04 10 00 10 01`.

### Pump speed setpoint API

Use `GET /api/v1/pumps/pump-1/speed-setpoint` to read the commanded
setpoint and `PUT` with `Content-Type: application/json` to change it.
The body is a JSON object with a single integer `value` field. The value
uses the simulator's raw units. A successful response returns
`{"value":4128}` for a setpoint of 4128.

The HTTPS gateway maps this resource to holding register 15 of the
configured OT device. The read and write go through the same parser and
policy as `POST /modbus`. With the controlled-writes policy, setpoints
4096 through 4351 are allowed. An out-of-policy value returns HTTP 403.
A successful write means the OT device acknowledged the setpoint.

```sh
CERT=/tmp/sonata-demo-tls/cert.pem
ENTERPRISE_IP=192.168.1.248
PUMP_URL=https://sonata.test/api/v1/pumps/pump-1/speed-setpoint
pump_request() {
  curl --http1.1 -sS -i --cacert "$CERT" \
    --cert /tmp/sonata-demo-tls/client-cert.pem \
    --key /tmp/sonata-demo-tls/client-key.pem \
    --resolve "sonata.test:443:$ENTERPRISE_IP" "$@" "$PUMP_URL"
}

pump_request
pump_request -X PUT -H 'Content-Type: application/json' --data '{"value":4128}'
pump_request -X PUT -H 'Content-Type: application/json' --data '{"value":5000}'
pump_request  # The setpoint still reads back as 4128.
```

## Run the Sonata smoke test

With the on-board simulator in its initial state, run the following from the
repository root. Set `ENTERPRISE_IP` to the board's IPv4 address on VLAN 200.

```sh
sh src/cds_demo/smoke_test.sh "$ENTERPRISE_IP" \
  /tmp/sonata-demo-tls/cert.pem \
  /tmp/sonata-demo-tls/client-cert.pem /tmp/sonata-demo-tls/client-key.pem
```

The test first checks that a client without the enrolled key cannot complete
TLS authentication. It then checks the HTTPS health response, reads holding
registers 0 and 1,
expects HTTP 400 for a truncated read request, and confirms that the default
policy denies a register write. It does not change register values.
The policy decision can also be checked without Sonata using
`python3 src/cds_demo/policy_default_host_test.py` from the repository root.

## Run an external OT simulator

The PyModbus server provides the same 16 holding registers as the on-board
simulator. Addresses 0–15 start at `0x1000`–`0x100f`. It supports reading
holding registers and writing one or more registers. Restarting the server
restores the initial values.

On the host connected to OT VLAN 100, set `OT_IP` to that host's IPv4 address
on the VLAN. Run these commands from the repository root with Python 3.10 or
later.

```sh
python3 -m venv /tmp/sonata-ot-venv
/tmp/sonata-ot-venv/bin/python -m pip install -r src/cds_demo/requirements-ot.txt
/tmp/sonata-ot-venv/bin/python src/cds_demo/simulated_ot_server.py --bind "$OT_IP"
```

The server listens on TCP port 502 with unit ID 1 by default. If your OS
restricts port 502, run the server with the privileges needed to bind it.
For a loopback-only test, you can omit `--bind` and use `--port 1502`.
Sonata's OT egress connects on port 502.

Build the gateway with `--gateway-ot-host="$OT_IP"` and the usual HTTPS
credentials. If you set a different server unit with `--unit`, set
`--gateway-ot-unit` to the same value. Once both VLANs have IPv4 connectivity,
you can run the same HTTPS smoke test before making any writes.
Keep the Modbus TCP listener on the lab OT network.

## Run the HTTPS demo with Docker Compose

On a native Linux host with Docker Engine and current Docker Compose v2,
connect a dedicated Ethernet interface to Sonata directly or through a switch
port carrying tagged VLANs 100 and 200. The launcher uses Docker macvlan to
create the tagged subinterfaces and starts the PyModbus simulator and web UI.
Use a lab link with the demo addresses available.

Flash Sonata with the HTTPS firmware once. Build it with the static address
options above and `--gateway-ot-host=192.168.10.11`. Keep the
`cert.pem` used for that build. For a controlled-write demonstration, also
select `--gateway-policy=src/cds_demo/policies/controlled-writes.toml` as
described below.

From the repository root, replace `enp3s0` with the Linux interface connected
to Sonata and run:

```sh
src/cds_demo/start-demo.sh up enp3s0 /tmp/sonata-demo-tls/cert.pem
src/cds_demo/start-demo.sh check enp3s0
```

Open `http://127.0.0.1:8080` on the Linux host. The browser port is
loopback-only. Set `CDS_WEB_PORT` if that port is already in use. The UI
joins both lab VLANs so it can compare a request through Sonata with the
same request sent directly to the simulator. The `check` command reads
one holding register along both paths and compares the results.

Stop the demo with `src/cds_demo/start-demo.sh down enp3s0`. Use the manual
Sonata and PyModbus instructions above for a direct macOS setup.

## Use the Modbus web client

Using the Python environment for the external OT simulator, start the local
web client with the certificate used to build Sonata's firmware.

```sh
/tmp/sonata-ot-venv/bin/python src/cds_demo/modbus_web_client.py \
  --cert /tmp/sonata-demo-tls/cert.pem \
  --client-cert /tmp/sonata-demo-tls/client-cert.pem \
  --client-key /tmp/sonata-demo-tls/client-key.pem
```

Open `http://127.0.0.1:8080`, choose a demo, then select **Via Sonata HTTPS**
or **Direct to OT device**. **Pump setpoint** reads or writes the pump speed
setpoint. **Edge AI occupancy** reads the camera-derived detection state and
confidence threshold, or writes a new threshold from 0.0% to 100.0% (the
device stores this as 0–1000 in tenths of a percent). **Raw registers** reads
a holding-register range or writes one register. The gateway remains the
authority for requests sent through Sonata; direct OT mode is useful for
comparison and bypasses gateway policy.

By default the client uses `192.168.1.248:443` for Sonata and
`192.168.10.11:502`, unit 1, for the OT device. For the Raspberry Pi occupancy
demo, set `--ot-ip 192.168.10.12`. Use `--gateway-ip`, `--ot-ip`, `--ot-port`,
or `--unit` if your lab uses different settings. Run the client without
`sudo`.

### Demonstrate a gateway policy denial

The default Sonata build allows holding-register reads and denies writes.
`--gateway-read-only=y` explicitly selects the same behavior. Keep the external
OT simulator running, select **Via Sonata HTTPS**, and try writing to a register
in the simulator's range (0–15). The client will report **Blocked by the gateway
policy (HTTP 403)**. The same write via **Direct to OT device** succeeds
against the simulator. Use a direct read to check the value and restore it
afterward if you want to repeat the smoke test.

### Build with a TOML gateway policy

Select a policy when configuring the firmware. The build requires the CHERIoT
Rust compiler and a host C linker (`build-essential` in the devcontainer).
For an external OT simulator, include your usual `--gateway-ot-host` setting.

```sh
xmake config --sdk=/cheriot-tools/ --board=sonata \
  --rc=/cheriot-tools/bin/rustc \
  --gateway-tls-credentials=/path/to/credentials.h \
  --gateway-read-only=n \
  --gateway-policy=src/cds_demo/policies/read-only.toml
xmake
```

The host build validates the TOML and compiles it into a static Rust rule
table, recording the source path and SHA-256 in Cargo's build output. Edit
the policy and rebuild and flash the image to change the policy on the board.
Omit the option on a clean configuration or pass `--gateway-policy=` to
return to the default read-only C++ policy.

The example [read-only policy](src/cds_demo/policies/read-only.toml) permits
holding-register reads within registers 0–15. The
[deny-all policy](src/cds_demo/policies/deny-all.toml) permits no requests.
A version 1 policy must declare `default = "deny"` and may contain up to 64
`[[allow]]` rules. Each rule defines an `operation`, an inclusive
`first_register` and `last_register`, and a positive `max_quantity`.
Supported reads are `read_holding_registers`, `read_input_registers`,
`read_coils`, and `read_discrete_inputs`. For bit reads, the address fields
still use the names `first_register` and `last_register`. The write operations
are `write_single_register`, `write_multiple_registers`, `write_single_coil`,
and `write_multiple_coils`. Coil writes require a TOML policy.

Write rules may set inclusive `min_value` and `max_value` limits. An
omitted bound uses the operation's full range on that side (0–65535 for
registers and 0–1 for coils). All values in a multi-write and the entire
address range must match one rule before the request goes to OT. Limits
on read rules are rejected during the build.

For holding-register replies, the optional `[release.holding_registers]` section
requires `default = "deny"`. It accepts up to 64 `[[release.holding_registers.allow]]`
entries, each with one unique `register` and inclusive `min_value` and `max_value`.
Every register in the reply must pass its own rule before any values are released.
An empty allowlist withholds every holding-register read. Omitting the section
preserves default-allow release after egress validation. See the
[occupancy profile](src/cds_demo/policies/occupancy.toml) and its
[synthetic reply test](src/cds_demo/occupancy.md#demonstrate-a-withheld-reply).

To exercise the four address spaces, select
`--gateway-policy=src/cds_demo/policies/read-spaces.toml` and run:

```sh
CDS_SMOKE_PROFILE=read-spaces sh src/cds_demo/smoke_test.sh \
  "$ENTERPRISE_IP" /tmp/sonata-demo-tls/cert.pem \
  /tmp/sonata-demo-tls/client-cert.pem /tmp/sonata-demo-tls/client-key.pem
```

The profile permits coil address 0 and denies discrete input address 0.
Both demo OT endpoints provide the same data for these checks.
The [controlled-writes profile](src/cds_demo/policies/controlled-writes.toml)
permits selected holding-register writes and limits coil 0 to off and coils
8–9 to on. Select it with `--gateway-policy` and run the policy smoke test
with `CDS_SMOKE_PROFILE=controlled-writes` against a simulator. This test
writes to the simulator and checks by reading back after denied writes.
Restart the simulator to restore its initial coil values.

The Rust decision compartment checks the normalized operation without
parsing TOML or allocating memory. One rule must cover the entire request.
For the read-only profile, a read of register 15 should succeed, a read of
registers 15–16 should return HTTP 403, and a write should return HTTP 403.
Run the evaluator tests on a host Rust toolchain with
`cargo test --locked --manifest-path src/cds/policy_table/Cargo.toml`.

To fuzz the evaluator on an x86-64 Linux or supported macOS host, install a
nightly Rust toolchain, a C++ compiler, and `cargo-fuzz`. From the repository
root, run:

```sh
rustup toolchain install nightly-2026-09-01 --profile minimal
cargo install cargo-fuzz --version 0.13.2 --locked
cd src/cds/policy_table
cargo +nightly-2026-09-01 fuzz run policy_evaluator -- -max_total_time=300 -max_len=512
```

The target checks decisions for all supported Modbus functions against an
independent interval and value calculation. It also checks rule order, an
unrelated rule, and the empty-policy denial. CI runs it for 30 seconds on each
push and pull request. A failing input is saved under
`src/cds/policy_table/fuzz/artifacts/` and uploaded from CI; replay it with
`cargo +nightly-2026-09-01 fuzz run policy_evaluator fuzz/artifacts/policy_evaluator/<file>`
from `src/cds/policy_table`.

## Modbus TCP framing demo

This Sonata image listens on VLAN 200, TCP port 502. It returns Modbus
exception 1 (Illegal Function) for each complete frame and preserves the
client's transaction and unit IDs. Only the client-side network stack is
linked. The listener closes connections on invalid framing, after 10 seconds
idle, when a started frame takes more than 5 seconds to complete, after 32
frames, or after a 30-second session deadline. A complete request received
before the deadline finishes and gets its reply before the connection closes.

Configure and build the separate image in the devcontainer:

```sh
xmake config -c --sdk=/cheriot-tools/ --board=sonata \
  --gateway-modbus-tcp=y --gateway-enterprise-ipv4=192.168.1.248 \
  --builddir=build/modbus-tcp-framing
xmake build modbus_tcp_framing_demo
/cheriot-tools/bin/cheriot-audit --board build/modbus-tcp-framing/board.json \
  --firmware-report build/modbus-tcp-framing/cheriot/cheriot/release/modbus_tcp_framing_demo.json \
  --module audit/firmware_audit.rego --query data.firmware_audit.framing_allow
xmake run modbus_tcp_framing_demo
```

The xmake run step produces a slot 1 UF2. Copy that image to the SONATA
volume from the host if the devcontainer cannot access the volume. After
reset, run the smoke test from the Mac with the demo's PyModbus environment:

```sh
python3 src/cds_demo/modbus_tcp_framing_smoke.py 192.168.1.248 --timeouts --sessions
```

## Modbus TCP policy proxy demo

The proxy accepts plain Modbus TCP on VLAN 200, port 502. Client unit **1**
maps to the configured device on VLAN 100. The OT unit is selected by
`--gateway-ot-unit` and defaults to 1. Each mapped PDU goes through the
same parser, enforcement point and TOML policy as the HTTPS gateway.
The reply uses the original client's transaction and unit IDs.

Use the external PyModbus simulator and select the controlled-writes policy:

```sh
xmake config -c --sdk=/cheriot-tools/ --board=sonata \
  --rc=/cheriot-tools/bin/rustc --gateway-modbus-tcp-proxy=y \
  --gateway-enterprise-ipv4=192.168.1.248 --gateway-ot-ipv4=192.168.10.248 \
  --gateway-ot-host=192.168.10.11 \
  --gateway-policy=src/cds_demo/policies/controlled-writes.toml \
  --builddir=build/modbus-tcp-proxy
xmake build modbus_tcp_proxy_demo
/cheriot-tools/bin/cheriot-audit --board build/modbus-tcp-proxy/board.json \
  --firmware-report build/modbus-tcp-proxy/cheriot/cheriot/release/modbus_tcp_proxy_demo.json \
  --module audit/firmware_audit.rego --module audit/profiles/simulator.rego \
  --query data.firmware_audit.proxy_allow
xmake run modbus_tcp_proxy_demo
```

The proxy reports unmapped units as `0x0a` (Gateway Path Unavailable)
and policy denials as `0x02` (Illegal Data Address), including denials of
write values. A malformed PDU reports `0x03`. A malformed TCP header closes
the connection. Recognised OT Modbus exceptions pass through. An OT timeout
returns `0x0b`, and other downstream failures return `0x04`. The proxy leaves
write retries to the client.
The proxy also closes each client connection after 32 frames or 30 seconds,
then accepts the next client. Clients that need more requests must reconnect.

With the updated simulator running and the proxy image flashed, run the
following from the Mac using the same PyModbus environment as the simulator.
The test writes to the simulator and restores its original setpoint.

```sh
python3 src/cds_demo/modbus_tcp_proxy_smoke.py 192.168.1.248
```

For the exception and missing-acknowledgement checks, restart the OT simulator
with `--proxy-faults` and pass `--faults` to the smoke test. In this mode the
simulator returns Device Busy for a single read of register 13, counts lost
acknowledgements in register 14, and applies a write of `0x10fe` to register 15
without sending its acknowledgement. The test checks the timeout and reads
back the setpoint and counter to verify that the proxy sent exactly one write.

## Firmware release preparation

The manual [firmware candidate workflow](.github/workflows/firmware-candidate.yml)
prepares the credential-free Sonata Modbus TCP proxy image from `main`. It
builds and audits the image, packages the UF2 with its board report and selected
policy, writes `SHA256SUMS` and `BUILD-INFO.json`, and creates a signed GitHub
build provenance attestation. A separate job downloads the package and verifies
the hashes, signing workflow, source commit, and source branch. The candidate is
kept as a GitHub Actions artifact for seven days. This workflow does not create
a tag, GitHub Release, or permanent firmware download.

To inspect a candidate, run the workflow manually on `main`, then use its run
ID to download the `sonata-proxy-candidate` artifact. Set `EXPECTED_COMMIT`
to the full commit SHA shown by that run. From the downloaded directory, check
the file hashes and the signed provenance of both the firmware and hash list:

```sh
gh run download RUN_ID --name sonata-proxy-candidate --dir release-candidate
cd release-candidate
: "${EXPECTED_COMMIT:?Set EXPECTED_COMMIT to the run commit SHA}"
gh attestation verify SHA256SUMS \
  --bundle provenance.json \
  --repo capability-networks/modbus-cds-demonstrator \
  --signer-workflow capability-networks/modbus-cds-demonstrator/.github/workflows/firmware-candidate.yml \
  --source-ref refs/heads/main --source-digest "$EXPECTED_COMMIT"
sha256sum --check SHA256SUMS
gh attestation verify modbus_tcp_proxy_demo.slot1.uf2 \
  --bundle provenance.json \
  --repo capability-networks/modbus-cds-demonstrator \
  --signer-workflow capability-networks/modbus-cds-demonstrator/.github/workflows/firmware-candidate.yml \
  --source-ref refs/heads/main --source-digest "$EXPECTED_COMMIT"
```

Before an official release, review the selected policy, toolchain digest, and
pinned Ubuntu snapshot used for the host compiler, run the board smoke tests
on the exact candidate image, and decide how a device will verify
firmware before flashing or booting it. Provenance verifies where the
downloaded image came from; it does not provide on-device secure boot.
The HTTPS image must first stop embedding its TLS private key, using a device
credential provisioning design. It must not be packaged or published while
that key remains in firmware. Promotion should use the verified candidate
bytes, with a separate reviewed publication step.

## Repository layout

- `src/cds/` contains the HTTPS ingress, Modbus parser, policy compartments, and OT egress.
- `src/cds/proofs/` contains the CBMC harnesses for the gateway C++.
- `src/cds_demo/` contains the simulated OT endpoint, demo VLAN configuration, and TLS credential script.
- `src/network/` contains the shared Ethernet driver and network integration.
- `src/modbus/` contains the libmodbus integration.
- `audit/` contains the Rego policy that `cheriot-audit` runs against the firmware linker report.

See [VERIFICATION.md](VERIFICATION.md) for what each proof and test layer covers, and what it leaves unproven.
