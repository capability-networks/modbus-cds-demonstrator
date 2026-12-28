# Firmware privilege audit

CHERIoT Audit checks the linker report for the gateway firmware. The Rego policy requires the ingress, parser, enforcement, decision and egress compartments to expose the expected call path. It also checks the following boundaries.

- Only egress can invoke the selected OT endpoint. The simulated endpoint has no OT TCP connection authority. The external endpoint holds one OT TCP connection capability for port 502. The HTTPS ingress holds one enterprise TCP listener capability for port 443. The Modbus TCP ingress holds one enterprise TCP listener capability for port 502.
- Enterprise and OT have separate stack compartments and socket sealing keys. Only the respective firewall can call its port of the shared Ethernet driver.
- The shared Ethernet driver owns the Ethernet SPI capability and can acknowledge its interrupt. The Sonata entropy compartment may observe the interrupt without acknowledging it.
- Gateway compartments have no shared-object imports. The policy decision compartment has one status thread and owns the RGB LED capability. Each firmware variant must have exactly one thread for each configured entry point. Sonata requires the status worker and, when the logger is linked, both the banner and log worker. The HTTPS and Sail images also require the demo startup thread. Additional thread roots fail the audit.

The audit checks direct `LibraryFunction` imports in HTTPS ingress and the four core Modbus compartments. HTTPS ingress may use `crt`, `freestanding`, `stdio`, and `string`. BearSSL is compiled into ingress itself. Parser, enforcement, and egress may use `freestanding` and `compartment_helpers`. Policy decision may use `locks`. Each provider must match the linked text file recorded for the approved library. This checks provider identity within the linker report; library contents and transitive dependencies are outside this rule.

Parser, enforcement, and egress may import no entry points directly from the scheduler or allocator. Policy decision may import only the scheduler functions `thread_systemtick_get` and `thread_sleep` for its status LEDs. Approved libraries can have their own RTOS dependencies.

For an intentional diagnostic build with egress tracing, add `--module audit/profiles/egress_trace.rego` to the audit command. This permits the SDK `debug` library for egress only. For HTTPS ingress tracing, add `--module audit/profiles/https_ingress_trace.rego`. A build tracing both compartments requires both modules. Standard firmware and release CI use the baseline allowlist.

On Sonata, LED 0 reports read decisions and LED 1 reports write decisions.
Green means allowed, red means denied, and each indication clears after three
seconds. Unclassified operations do not light either LED.

After building the HTTPS-enabled Sonata firmware for the occupancy Pi at `192.168.10.12`, run this from the repository root with the CHERIoT SDK tools on your path.

```sh
cheriot-audit \
  --board build/board.json \
  --firmware-report build/cheriot/cheriot/release/modbus_cds_demo.json \
  --module audit/firmware_audit.rego \
  --module audit/profiles/occupancy.rego \
  --query 'data.firmware_audit.external_allow'
```

A passing audit returns `true`. For diagnostics, query `sort(data.firmware_audit.violations)` for the gateway rules and `data.rtos.valid` for built-in RTOS checks. CI builds and audits each variant with its own query under `data.firmware_audit`.

| Variant | Firmware target | Audit query |
| --- | --- | --- |
| Network-free Sail | `modbus_cds_demo` | `sail_allow` |
| Sonata HTTPS with simulated OT | `modbus_cds_demo` | `simulated_allow` |
| Sonata HTTPS with external OT | `modbus_cds_demo` | `external_allow` |
| Sonata Modbus TCP framing | `modbus_tcp_framing_demo` | `framing_allow` |
| Sonata Modbus TCP proxy | `modbus_tcp_proxy_demo` | `proxy_allow` |

For external HTTPS and the TCP proxy, load one independently reviewed deployment profile. The socket capability's host must match its `approved_ot_host` string exactly. Use `profiles/occupancy.rego` for the Pi at `192.168.10.12`, `profiles/simulator.rego` for the simulator at `192.168.10.11`, and `profiles/ci.rego` for the CI and candidate builds at `192.0.2.10`. To commission another destination, copy a profile and set the approved IP or hostname from the deployment specification. A hostname approval checks the configured name at link time. Sail, framing and simulated OT require no profile.

For a local audit, substitute the target and query from the table. Use the board and firmware reports from the same build directory. The proxy audit requires the TCP ingress to call the parser, the parser to call the policy enforcement point, and the policy enforcement point to call both the policy decision point and egress. Only egress can invoke the OT endpoint. The framing audit requires exactly one enterprise IPv4 listener on port 502 with two slots. It rejects additional socket authorities, including outbound connections, and applies the Sonata Ethernet and sealing-key ownership checks. The Sail audit rejects socket authorities, network sealing keys, and imports for the Sonata Ethernet SPI window or interrupt, regardless of which compartment holds them. CI checks both profiles against modified copies of their linker reports.

The audit checks static authority recorded at link time. The selected TOML policy determines which requests the decision compartment allows at runtime. The proxy CI build uses the controlled-writes policy. The shared Ethernet driver and its VLAN handling remain trusted for traffic separation.
