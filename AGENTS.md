# Repository Guidelines

## Project structure

The CHERIoT gateway firmware lives in `src/cds/`. Follow a request from ingress through parsing, policy enforcement and decision, then egress. The Rust policy evaluator is in `src/cds/policy_table/`. Modbus and network adapters live in `src/modbus/` and `src/network/`.

Use `src/cds_demo/` for host tools, the OT simulator, smoke tests and web client assets. Its `policies/` directory contains TOML rules governing Modbus operations. The Rego rules in top-level `audit/` audit the firmware linker report for compartment authority. Machine-checked proofs of the gateway C++ live in `src/cds/proofs/`. Vendored dependencies live in `third_party/` and the technical paper in `whitepaper/`.

## Build and run

Run commands from the repository root. For the HTTPS Sonata demo, use the CHERIoT development toolchain. Generate credentials once in a new directory, then configure, build and run the firmware:

```sh
sh src/cds_demo/generate_tls_credentials.sh /tmp/sonata-demo-tls
xmake config --sdk=/cheriot-tools/ --board=sonata \
  --gateway-tls-credentials=/tmp/sonata-demo-tls/credentials.h
xmake
xmake run
```

Keep generated keys, credential headers and firmware images out of Git. See [README.md](README.md) for VLAN setup, external OT endpoints and hardware smoke-test arguments.

## Style and testing

Match nearby code. Gateway C++ uses four spaces per indentation level, braces on separate lines, and names such as `ModbusOperation` and `modbus_policy_decide`. Python and Rust use four spaces and snake_case functions. Name standalone Python host checks `*_test.py`.

- Run `python3 src/cds_demo/policy_default_host_test.py` for the default policy.
- Run `cargo test --locked --manifest-path src/cds/policy_table/Cargo.toml` for evaluator tests.
- Run `python3 src/cds_demo/prepare_release_candidate_test.py` for packaging changes.
- Run `sh src/cds/proofs/enforcement/run.sh` for the CBMC proof of the enforcement point.

For policy changes, exercise both permitted and denied operations. For compartment changes, check the linker report using [the audit instructions](audit/README.md). See [VERIFICATION.md](VERIFICATION.md) for what each proof and test layer covers, and what it leaves unproven. CI also fuzzes the evaluator and builds multiple firmware configurations.

## Commits and pull requests

Use Conventional Commits with an imperative summary, for example `feat(policy): show read decisions on Sonata LEDs`. The pre-commit configuration provides a commit-message hook. Keep each commit focused. In a pull request, describe the behaviour change, affected firmware configuration and checks run. Identify any checks that still require hardware.
