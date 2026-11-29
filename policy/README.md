# Firmware privilege audit

CHERIoT Audit checks the linker report for the gateway firmware. The Rego policy requires the ingress, parser, enforcement, decision and egress compartments to expose the expected call path. It also checks the following boundaries.

- Only egress can invoke the selected OT endpoint. The simulated endpoint has no OT TCP connection authority. The external endpoint holds one OT TCP connection capability for port 502. The HTTPS ingress holds one enterprise TCP listener capability for port 443.
- Enterprise and OT have separate stack compartments and socket sealing keys. Only the respective firewall can call its port of the shared Ethernet driver.
- The shared Ethernet driver owns the Ethernet SPI capability and can acknowledge its interrupt. The Sonata entropy compartment may observe the interrupt without acknowledging it.
- Gateway compartments have no shared-object imports. Thread entry points cannot start execution directly in the parser, policy compartments, egress or OT endpoint.

After building the HTTPS-enabled Sonata firmware, run this from the repository root with the CHERIoT SDK tools on your path.

```sh
cheriot-audit \
  --board build/board.json \
  --firmware-report build/cheriot/cheriot/release/modbus_cds_demo.json \
  --module policy/security.rego \
  --query 'data.my_policy.allow'
```

A passing audit returns `true`. For diagnostics, query `sort(data.my_policy.violations)` for the gateway rules and `data.rtos.valid` for built-in RTOS checks. CI checks the simulated and external OT variants separately. The network-free Sail build uses `data.my_policy.sail_allow`.

The audit checks static authority recorded at link time. The Modbus decision compartment still uses the demo allow policy. Review the configured OT hostname separately to confirm it is the intended device. The shared Ethernet driver and its VLAN handling remain trusted for traffic separation.
