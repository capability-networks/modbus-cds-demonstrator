# Enterprise-to-OT security review

Reviewed 2026-12-06. This review covers the HTTPS and Modbus TCP proxy request
paths in this lab demonstrator. The paths cross the enterprise VLAN, an ingress
compartment, the Modbus parser, policy enforcement and decision compartments,
the OT egress compartment, and the OT VLAN or on-board simulator. The protected
assets are OT register values and availability. The shared Ethernet driver and
its VLAN handling are part of the trusted path.

## Findings ranked by impact

1. **High, fixed: the default policy permitted register writes.** Before the
   fix, the `#else` branch of `src/cds/policy_decision.cc` allowed every
   supported operation except coil writes. A client on the enterprise VLAN
   could submit function 6 or 16 to `POST /modbus` and have the write forwarded
   to OT, even when no write rule was selected. The host regression
   `python3 src/cds_demo/policy_default_host_test.py` returned exit status 2
   before the fix because a function 6 write was allowed. It now passes: the
   default permits holding-register reads only. A TOML rule must explicitly
   permit a write. The default Sonata smoke test now checks for HTTP 403 on a
   function 6 request.

2. **Medium, fixed in source: HTTPS clients were not authenticated.**
   Previously, `src/cds/https_ingress.cc` accepted `POST /modbus` and setpoint
   requests from any client that could reach the enterprise VLAN. The gateway
   now requires TLS proof of possession of one pinned P-256 client public key
   before parsing HTTP. The demo credential script creates the matching client
   certificate and private key, and the board smoke test checks that a client
   with no certificate cannot complete the handshake. A host BearSSL handshake
   check accepted the enrolled client and rejected absent and different keys;
   board validation is still pending. The pin has no certificate expiry check,
   supports only one client, and must be rotated by rebuilding the image. This
   change covers only the HTTPS image: the separate Modbus TCP proxy remains
   unauthenticated and must be kept on its isolated lab network. The HTTPS
   server still uses P-256 ECDSA/ECDHE in TLS 1.2, so the path is not yet
   post-quantum protected.

3. **Medium, mitigated in source: one Modbus TCP client could monopolize the
   proxy.** Previously, `modbus_tcp_ingress_run()` served one connection until
   it closed. A client sending valid frames more often than the 10-second idle
   deadline could prevent the next client from being served indefinitely. The
   ingress now closes a session after 32 frames or 30 seconds, whichever comes
   first. The session deadline also limits waits while receiving a frame.
   A request fully received before the deadline is completed and replied to,
   so an in-flight OT write is not intentionally left without its reply.
   Reproduce the old issue on the isolated lab proxy by keeping one client
   active while a second sends a read. After the fix, run the framing smoke
   test with `--sessions` to check that the second client receives its reply
   after both the frame and time limits. Hardware validation is pending.
   Repeated reconnections can still compete for the listener; this change
   bounds the hold time of one connection.

## Validation

- Host policy regression failed before the fix and passed afterward, including
  the explicit `GATEWAY_READ_ONLY` build mode.
- `cargo test --locked --manifest-path src/cds/policy_table/Cargo.toml`: five
  policy evaluator tests passed.
- `sh -n src/cds_demo/smoke_test.sh` and `git diff --check` passed.
- The HTTPS image with the pinned P-384 client key built successfully in the
  repository's pinned CHERIoT devcontainer. The `simulated_allow` privilege
  audit returned `true`.
- A loopback BearSSL server using the firmware's TLS setup rejected missing
  and different client keys and accepted the enrolled key. The Sonata board
  and VLAN lab were unavailable, so the board smoke test remains unverified.
- The client pin was subsequently changed from P-384 to P-256 so that both
  peers use one curve. The P-256 image was built and flashed, and the enrolled
  client completes the handshake in 2.15 s, down from 5.57 s, across three
  consecutive connections. The rejection checks above have not been validly
  repeated against it: the lab Ethernet link dropped part way through, so
  missing and different client keys remain unverified on the P-256 build.
