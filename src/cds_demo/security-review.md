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

2. **Medium, open: HTTPS clients are not authenticated.**
   `src/cds/https_ingress.cc` sets up server-side TLS and handles `POST /modbus`
   and the setpoint resource without checking a client identity. The test
   certificate authenticates the gateway to the client; it does not identify
   the client. Any client able to reach the enterprise VLAN can read within
   the selected policy and, when an explicit write policy is installed, perform
   its permitted writes. To reproduce on an isolated Sonata lab network,
   configure `controlled-writes.toml`, then run the README's `curl` request
   to write an allowed setpoint using only the server CA certificate. The
   request needs no client certificate or token. This was verified from the
   ingress code; a board run was not available for this review. Add client
   authentication or a trusted upstream access control before placing the
   gateway on a network with untrusted enterprise clients.

3. **Medium, open: one Modbus TCP client can monopolize the proxy.**
   `modbus_tcp_ingress_run()` accepts one client and calls `serve_frame()` in
   a loop until that connection closes. There is an idle deadline per frame,
   but no connection lifetime or request limit. To reproduce on the isolated
   lab proxy, keep one client connected and send a valid read frame more often
   than the 10-second idle deadline, then try a read from a second client. The
   second request waits while the first client owns the serving loop. This
   follows from the source control flow and has not been timed on Sonata.
   Bound each session's lifetime or frames served if multiple clients must
   share the proxy fairly.

## Validation

- Host policy regression failed before the fix and passed afterward, including
  the explicit `GATEWAY_READ_ONLY` build mode.
- `cargo test --locked --manifest-path src/cds/policy_table/Cargo.toml`: five
  policy evaluator tests passed.
- `sh -n src/cds_demo/smoke_test.sh` and `git diff --check` passed.
- The xmake command, Sonata board and VLAN lab were unavailable here, so the
  firmware build, privilege audit and board smoke tests remain unverified.
