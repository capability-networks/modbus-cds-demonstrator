# Machine-checked proofs of the gateway C++

Proofs live beside the code they prove. The Rust half of the same pipeline keeps
its Kani harnesses in `src/cds/policy_table/src/proofs.rs`; the C++ half keeps
its CBMC harnesses here. See [VERIFICATION.md](../../../VERIFICATION.md) for how
this fits with the link-time authority audit, the fuzz jobs and the host tests.

| Directory | Tool | Subject |
| --- | --- | --- |
| `enforcement/` | CBMC 6.11 | `src/cds/policy_enforcement.cc` |

## Running the enforcement proof

CBMC is not vendored. Install 6.11 or later, then run from anywhere:

```sh
sh src/cds/proofs/enforcement/run.sh
```

`run.sh` changes to the repository root itself, so it needs no particular
working directory. Extra arguments pass through to `cbmc`, which is useful for
counterexamples:

```sh
sh src/cds/proofs/enforcement/run.sh --trace
```

The runner checks each harness separately. Each must report `VERIFICATION SUCCESSFUL`. Exit status is 0 on success, 6 on a conversion error and
10 on a verification failure.

## Layout

```
enforcement/
  run.sh          cbmc invocation: flags, include order, sources
  admission.cpp   normalised operation shapes admitted to policy
  dispatch.cpp    approval and dispatch integrity harness
  return_code.cpp return codes and call counts for a pump write
  holding_reply.cpp request/reply correlation and release of holding-register reads
  shim/           headers that replace the firmware's, for the proof build only
    compartment.h       defines __cheri_compartment() away
    modbus_buffer.hh    models modbus_claim_buffer and the CHERI builtins
```

`shim/` is deliberately named for what it does: it contains a
`modbus_buffer.hh` that **shadows** the real `src/cds/modbus_buffer.hh`. `run.sh`
puts `-I shim` ahead of `-I src/cds` so the proof build gets the model. Never add
this directory to a firmware include path.

## What the proof establishes

`dispatch.cpp` stubs both policy decisions and `modbus_egress_execute`, so only
the enforcement point is under test. `main()` either builds one concrete
legitimate pump write or scrambles the whole `ModbusOperation` with
`__CPROVER_havoc_object`, and the policy stub scrambles the caller's buffer again
*after* deciding. Over all of that:

- **Enforcement memory accesses.** CBMC checks pointer dereferences and array
  bounds with arbitrary contents in a live, full-size operation object and a
  live reply buffer. The harness starts after wire decoding.
- **No dispatch without approval.** Egress is reached only if the policy was
  consulted exactly once and returned `Allow`.
- **At most one dispatch.** One call to enforcement invokes the egress stub at most once.
- **Input-to-decision integrity.** Whenever policy is called, its argument matches
  a by-value snapshot taken immediately before enforcement entry. This checks all
  five scalar fields and all 123 payload words for either policy verdict.
- **Check-and-use consistency.** The operation reaching egress is identical, in
  all five scalar fields and all 123 `values[]` words, to the one the decider
  approved — even though the caller's buffer is scrambled in between. This is the
  TOCTOU property, and it holds because enforcement copies into a private stack
  object before validating and passes that copy to both neighbours.
- **Dispatch after approval for every admitted shape.** Every approval reaches the
  pre-dispatch reply claim. Success requires exactly one egress call and failure
  requires zero. The harness records this claim between decision and egress, so
  a later claim failure cannot erase an observed dispatch.
- **Liveness for a legitimate request.** With successful buffer claims, the concrete pump write survives
  `valid_shape`, reaches the policy, and dispatches exactly when approved, so the
  gate is not vacuously closed.
- **The loop bound is sufficient.** `--unwinding-assertions` checks that all
  loops are fully unwound, so the result is not an artefact of
  truncating a loop.

### Admission to policy

With a successful input claim, `admission.cpp` checks that a symbolic
`ModbusOperation` reaches policy exactly once if its representation is
admissible, and zero times otherwise. Its specification maps function codes to
operation kinds, address spans, quantity limits and the number of usable payload
bits. All remaining bits must be zero, including padding in the final coil word.
It covers all eight supported function codes. The unclassified form admits other
codes from 1 through 127 only with zero address, quantity and payload. The
decision stub always denies, so every path must stop before egress.

### Return codes for the pump write

`return_code.cpp` varies the three claim outcomes, both policy verdicts and the
entire integer egress result independently. It checks register 15 with value
4128 using both the valid single-register quantity and a malformed quantity of
two. The first applicable row determines the outcome.

| Stage | Return | Dispatches |
| --- | --- | --- |
| Input claim fails | `-EINVAL` | 0 |
| Malformed quantity | `-EBADMSG` | 0 |
| Policy denies | `-EACCES` | 0 |
| Pre-dispatch reply claim fails | `-EINVAL` | 0 |
| Egress returns `-EBADMSG` | `-EPROTO` | 1 |
| Egress returns any other nonzero result | Original result | 1 |
| Egress succeeds and release policy denies | `-EACCES` | 1 |
| Release policy allows and final reply claim fails | `-EINVAL` | 1 |
| All stages succeed | 0 | 1 |

For this write the harness also checks that release reviews the dispatched operation and its returned reply exactly once after successful egress. On any failure, every byte in the caller’s reply buffer retains its initial value.

### Do not read the property count as coverage

CBMC reports **one property per source line**, not per unrolled iteration. The
123-iteration payload loop produces a single `dispatch preserves payload`
property with a symbolic index. It is still checked at every index — a probe with
a deliberate mismatch at index 122 was caught. Judge coverage by mutation
testing, not by counting properties.

### Confirming the proof is load-bearing

A proof that passes because it asserts nothing is worse than no proof. To check
this one still bites, reintroduce the bug it targets on a throwaway copy — never
on the real source:

```sh
mkdir -p /tmp/cbmc-mutant
sed 's/modbus_egress_execute(policyInput, out)/modbus_egress_execute(input, out)/' \
  src/cds/policy_enforcement.cc > /tmp/cbmc-mutant/policy_enforcement.cc
proof=src/cds/proofs/enforcement
cbmc --cpp11 --bounds-check --pointer-check --unwind 126 --unwinding-assertions \
  -I "$proof/shim" -I src/cds -I src/modbus \
  -I third_party/github.com/stephane/libmodbus/src \
  /tmp/cbmc-mutant/policy_enforcement.cc "$proof/dispatch.cpp"
rm -rf /tmp/cbmc-mutant
```

That mutant dispatches the caller's buffer instead of the approved snapshot. It
must fail, violating `dispatch preserves operation fields`
and `dispatch preserves payload`. To test the earlier handoff, change
`operation.start` after shape validation but before the decision call in a
temporary copy. Expect `decision preserves submitted operation fields` to fail.

## What the proof does not establish

- **The policy itself.** `modbus_policy_decide` is a stub returning
  `nondet_bool()`. Whether a given TOML table allows the right operations is
  proven separately by the Kani harnesses in `src/cds/policy_table/src/proofs.rs`.
- **Capability narrowing.** `cheri_bounds_set` and `cheri_permissions_and` are
  identity macros, so the proof shows the code passes a pointer to its own private
  copy, not that the capability handed to the decider is genuinely load-only and
  exactly bounded. That narrowing is what stops a compromised decider writing back
  through the pointer on hardware; it is assumed here, not checked.
- **Egress behaviour.** The stub returns a symbolic integer, so the
  single-dispatch check covers success and every error code. Device behaviour
  remains outside the harnesses.
- **Concurrency.** The harness models a caller mutating its buffer between calls,
  not a racing thread.
- **Heap claiming.** `modbus_claim_buffer` failure is purely symbolic; CHERIoT
  claim semantics are not modelled.

## Why the firmware source looks the way it does

`src/cds/policy_enforcement.cc` and `src/cds/modbus_operation.h` carry edits that
exist purely so CBMC's `--cpp11` frontend can compile them. They are not style
churn — do not revert them as cleanup.

**One pair is atomic.** `policy_enforcement.cc` includes `<modbus_buffer.hh>`
with angle brackets, and the `policy_enforcement` compartment in
`src/cds/xmake.lua` carries `add_includedirs(os.scriptdir(), ...)`. Angle
brackets are required because a quoted include searches the including file's own
directory first, so the real header would always win and the shim could never
apply. The `xmake.lua` entry is required because, with angle brackets, the
firmware build now needs `src/cds` on its include path to find the real header.
Dropping either half breaks the proof or the firmware build.

The remaining edits:

- `static constexpr` members became `enum : size_t`. Odr-used at `--cpp11`, the
  `constexpr` forms are undefined references.
- The anonymous-namespace lambda became `static valid_read()`.
- `uint32_t{UINT16_MAX}` became `uint32_t(UINT16_MAX)`; `operation{}` became an
  explicit `memset`; `auto *` became explicit types; `using namespace CHERI` was
  dropped for fully qualified names.
- `default:` in `valid_shape`'s switch is not dead code under verification: a
  scrambled `kind` byte can be 9–255, which no enumerator names.

## CBMC 6.11 C++ frontend constraints

These four cost a full debugging session to establish. Check them before
suspecting the firmware source when a harness fails to convert.

1. **An enum value cannot be a non-type template argument.**
   `modbus_claim_buffer<CHERI::Permission::Load>(...)` against `enum class
   Permission` fails with `template argument expression expected to be scalar
   constant, but got '/*enum*/0'`. Every spelling fails: `enum class`,
   `enum class : unsigned int`, and unscoped `enum` (the last differently — CBMC
   does not implement C++11 `Enum::Enumerator` lookup). Hence the shim models the
   permission set as `struct Permission { enum { Load = 0, Store = 1 }; };` with
   `template<int Permission>`, leaving the call site unchanged.
2. **No deduction of a trailing `typename` after an explicit argument.** The real
   header declares `template<CHERI::Permission Permission, typename T>`; CBMC
   rejects the single-argument call with `not enough template arguments (expected
   2, but got 1)`. The shim stays single-parameter with `const void *`. Clang
   accepts the real form, so this is a CBMC gap, not a source bug.
3. **`__CPROVER_r_ok`, `__CPROVER_w_ok` and `__CPROVER_object_size` exist only in
   the C frontend.** The symbols are in the binary and work in C mode, but
   `--cpp11` reports `symbol unknown`, and no flag registers them. Declaring them
   yourself does **not** bind the builtin — it creates a bodyless function, so the
   model silently becomes nondeterministic. Model claim failure symbolically
   instead and rely on `--pointer-check` plus live objects in `main()`.
4. **Property reporting is deduplicated per source line** while every unrolled
   index is still checked. See above.

## Keeping the harness in step with the source

`--unwind 126` is coupled to `ModbusOperation::MaxWriteRegisters = 123`, the trip
count of `valid_shape`'s zeroing loop. Raise the constant and raise the bound.
`--unwinding-assertions` is the safety net: if the bound is ever too small the run
fails loudly rather than proving less than it appears to. The two `memcpy` calls
and the `memset` do not consume the budget — CBMC models them as
`<builtin-library-memcpy>` rather than unrolling them.

CI runs this proof in `.github/workflows/build.yml`'s `cbmc-enforcement-proof`
job. It installs the pinned `ubuntu-24.04-cbmc-6.11.0-Linux.deb` release asset —
the same version the harness was developed against — and uploads the full CBMC
output as the `cbmc-enforcement-log` artifact.

Unlike `kani-policy-proofs`, the job does **not** feed code scanning. CBMC has no
SARIF output, and `cbmc-viewer` 3.12 offers none either: only an HTML report via
`--reportdir` and a `--json-summary`. Checked locally rather than assumed. If
code-scanning integration is ever wanted, it needs a converter from CBMC's
`--xml-ui` or `--json-ui` output to SARIF.

The job distinguishes exit 6 from exit 10 in its annotations, so a proof that
never compiled cannot be mistaken for one that passed.
