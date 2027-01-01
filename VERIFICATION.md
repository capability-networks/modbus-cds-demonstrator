# Verification

What is checked about this gateway, by which tool, and — just as important — what
each layer leaves unproven. No single layer here makes the gateway "verified";
they cover different stages of the request path and none of them spans the whole
of it.

A request travels **ingress → parser → enforcement → decision → egress**. The
layers below map onto that path unevenly, which is the point of this file.

## Layers

| Layer | Tool | Subject | Run locally | CI job |
| --- | --- | --- | --- | --- |
| Compartment authority | `cheriot-audit` + Rego | linker report | see below | `build`, `build-and-attest` |
| Rule evaluation | Kani 0.69.0 | `src/cds/policy_table` | `cargo kani -Z stubbing --manifest-path src/cds/policy_table/Cargo.toml --harness <name>` | `kani-policy-proofs` |
| Enforcement mediation | CBMC 6.11 | `src/cds/policy_enforcement.cc` | `sh src/cds/proofs/enforcement/run.sh` | `cbmc-enforcement-proof` |
| Evaluator unit tests | `cargo test` | `src/cds/policy_table` | `cargo test --locked --manifest-path src/cds/policy_table/Cargo.toml` | `policy-evaluator` |
| Evaluator fuzzing | cargo-fuzz 0.13.2 | `policy_evaluator` target | `cargo +nightly fuzz run policy_evaluator -- -max_total_time=30 -max_len=512` | `policy-fuzz` |
| libmodbus fuzzing | libFuzzer via clang | vendored libmodbus | `make -C third_party/github.com/stephane/libmodbus/tests/fuzz CC=clang smoke` | `libmodbus-fuzz` |
| Host behaviour | plain Python | default policy, release packaging | `python3 src/cds_demo/policy_default_host_test.py` | `default-policy` |
| Hardware smoke | PyModbus | flashed Sonata board | `sh src/cds_demo/smoke_test.sh` | none — needs a board |

### Compartment authority

`cheriot-audit` evaluates `audit/firmware_audit.rego` against the linker report of a
built firmware image. It checks the call graph and capability distribution: which
compartments may call which, who holds the OT and enterprise socket capabilities,
that enterprise and OT have separate stacks and sealing keys, that only the
respective firewall reaches its port of the shared Ethernet driver, and that
gateway compartments have no shared-object imports.

```sh
cheriot-audit \
  --board build/board.json \
  --firmware-report build/cheriot/cheriot/release/modbus_cds_demo.json \
  --module audit/firmware_audit.rego \
  --module audit/profiles/occupancy.rego \
  --query 'data.firmware_audit.external_allow'
```

This example audits the occupancy deployment. Select the matching deployment profile for other live OT builds. Five variants are audited, each with its own query. See
[audit/README.md](audit/README.md) for the variant table and the diagnostic
queries.

**Covers:** the static authority recorded at link time. **Does not cover:** what
any compartment decides to do with the authority it legitimately holds. A
compartment that is entitled to call egress and then calls it with an
unauthorised operation is invisible to this audit.

### Rule evaluation

Thirteen `#[kani::proof]` harnesses in `src/cds/policy_table/src/proofs.rs`, run as
a CI matrix, each against a specific TOML table from `src/cds_demo/policies/`.
They prove the Rust evaluator matches a written specification: that a single rule
matches exactly its address space and span, that two rules combine without
widening, that a packed coil write checks every requested bit, that an empty table
denies everything, and that extending a table allows exactly the prior or the new
match. The occupancy release harness checks the compiled holding-register policy for
every start address, quantity and reply value. A two-register read must satisfy both
the occupancy and confidence limits. Results upload as SARIF to code scanning under `kani/<scan>`.

**Covers:** the decision function's semantics for the shipped tables. **Does not
cover:** the C++ that calls it, or the FFI boundary between them.

### Enforcement mediation

CBMC checks pointer accesses and array bounds in `src/cds/policy_enforcement.cc`
using a live, full-size `ModbusOperation` with arbitrary contents and a live
reply buffer. The harness models buffer claims and substitutes stubs for the
policy and egress compartments.

Whenever enforcement calls policy, the five operation fields and all 123 payload
words match the caller’s input at enforcement entry. Each enforcement invocation
calls egress at most once. Every approval reaches the pre-dispatch reply claim.
A successful claim leads to exactly one dispatch and a failed claim leads to zero.
Every such dispatch follows
an `Allow` decision on the same request ID, operation kind, function, starting
address, quantity and all 123 payload words, even if the caller changes its input
after the decision. The observation point is the call to egress.

With successful buffer claims, a separate harness checks that policy receives
exactly the admissible shapes across all eight supported operation kinds and
the restricted unclassified form. Another harness checks the return code and dispatch count for a pump write to
register 15 and its malformed two-register variant, across buffer-claim failures,
independent request and release verdicts and every integer egress result. It checks that release denial withholds the reply after dispatch. A holding-register harness runs the production decision and enforcement code with
a symbolic value-policy verdict. It checks that kind, function, address and quantity
must match the admitted read, and that denial preserves every caller reply byte.
The proof assumes the
CHERI capability operations behave as modelled. Policy correctness, concurrent
execution and OT device behaviour require
separate evidence. [Harness details and mutation checks](src/cds/proofs/README.md)

### Fuzzing and tests

The evaluator fuzz job runs only 30 seconds per push — it is a smoke screen
against regressions, not a search. libmodbus fuzzing exercises the vendored
parser's robustness. The host tests check the default read-only policy and the
release-candidate packaging from the host, without a toolchain.

**Does not cover:** `src/cds/modbus_parser.cc`, which produces the
`ModbusOperation` that the enforcement proof then checks.

## What no layer covers

These are the residual gaps. Stating them plainly is the reason this file exists.

- **The Rust/C++ boundary.** Kani proves the Rust evaluator; CBMC proves the C++
  enforcement point with the evaluator *stubbed out*. Each side is verified
  against its own model of an operation. Nothing proves the two models agree on
  the representation crossing the compartment boundary. This is the largest
  unverified surface in the request path.
- **The parser.** The enforcement harness starts at the parser's output. Whether
  the parser safely decodes a wire PDU and produces the intended operation is a
  separate verification question. A well-formed operation can still represent
  the wrong register or function.
- **Capability enforcement at runtime.** The Rego audit proves the authority
  *graph*. It does not prove the hardware confines a compartment to it; that rests
  on CHERIoT's own correctness.
- **Ingress, TLS and HTTP.** No formal coverage of `https_ingress.cc`, the
  BearSSL configuration, or TLS credential handling. The audit constrains who may
  hold a listener capability, and nothing more.
- **Network stack and drivers.** The shared Ethernet driver and its VLAN handling
  are explicitly trusted for traffic separation, as
  [audit/README.md](audit/README.md) notes.
- **Hardware-only behaviour.** LED indication, UART event logging, and timing are
  exercised only by the on-board smoke tests.

## Adding a layer

Keep proofs beside the code they prove: Rust harnesses inside the crate, C++
harnesses under `src/cds/proofs/`. Reserve `audit/` for the link-time authority
policy only — it is not a general home for verification artefacts, and mixing the
two is what makes "policy" ambiguous in a repository that also has runtime policy
tables and a runtime policy engine.

When adding a proof, add its CI job to `.github/workflows/build.yml` alongside
`kani-policy-proofs` and `cbmc-enforcement-proof`: pin the tool version, make the
job fail loudly when the proof *could not run* rather than only when it found
something, and record in this file what the layer does *not* cover. SARIF upload
to code scanning depends on the tool emitting SARIF — Kani does, CBMC does not, so
the CBMC job uploads its raw log as an artifact instead.
