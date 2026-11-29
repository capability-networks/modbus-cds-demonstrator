# Regorus policy probe

The `gateway-regorus` xmake option selects the embedded rule in
`modbus.rego` for the existing policy decision compartment. The example
allows reads within holding registers 0–15 and denies writes. Omit the option
to use the existing demo policy.

Use a CHERIoT Rust compiler with `core` and `alloc` built for
`riscv32cheriot-unknown-cheriotrtos`, plus a host C linker for Cargo build
scripts and procedural macros. Starting from the repository root, configure
Sonata with the usual HTTPS credentials plus the Rust options.

```sh
xmake config --sdk=/cheriot-tools/ --board=sonata \
  --rc=/path/to/cheriot-rustc --gateway-regorus=y \
  --gateway-tls-credentials=/path/to/credentials.h
xmake
```

The current Sonata cross-build is blocked by `num-traits` 0.2.19, which
assumes that `usize::to_ne_bytes()` has the capability pointer width. A
temporary compatibility fix got through Rust compilation, but the firmware
link also needs math libcalls for `fma`, `frexp`, `ldexp` and `rint` that
the vendored SDK does not provide.

The compartment uses a dedicated 16 KiB allocation quota. The policy and
input stay in memory. Rule loading and evaluation errors return deny.
Allocator exhaustion or a Rust panic faults the compartment through the SDK's
abort path. The quota, stack usage and evaluation time need measurement on
Sonata before use beyond the probe.

Run the rule tests on a standard host Rust toolchain:

```sh
cargo test --locked --manifest-path src/cds/policy_rego/Cargo.toml
```
