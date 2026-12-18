# Fuzzing libmodbus

These optional targets use Clang's libFuzzer, AddressSanitizer, and
UndefinedBehaviorSanitizer. All library sources are compiled with instrumentation;
the normal library build is unchanged. Requires a POSIX system (Linux/macOS),
Clang with the libFuzzer runtime, and a configured source tree. On macOS use
Homebrew LLVM if Apple Clang does not provide libFuzzer.

From the repository root:

```sh
# Only needed if config.h has not yet been generated:
./autogen.sh
./configure

make -C tests/fuzz CC=clang
make -C tests/fuzz smoke
```

`smoke` runs 10,000 iterations per target using copies of the checked-in seeds.
The repository's GitHub Actions workflow runs this smoke target on every push
to `main` and every pull request targeting `main`.

If AddressSanitizer stalls before libFuzzer prints its startup banner, check the
compiler/runtime compatibility with your OS. On this macOS 27 / Homebrew LLVM 21
setup, a process sample showed a deadlock in ASan shadow-memory initialization.
For a UBSan-only run (without memory-error detection), rebuild explicitly:

```sh
make -C tests/fuzz -B all SANITIZERS='-fsanitize=fuzzer,undefined -fno-sanitize-recover=all'
make -C tests/fuzz smoke
```

Use `-B` again when switching sanitizer flags back to the default.

For a longer campaign, from `tests/fuzz`:

```sh
mkdir -p work/protocol work/data artifacts
cp corpus/protocol/* work/protocol/
cp corpus/data/* work/data/
./fuzz-protocol work/protocol -max_len=260 -max_total_time=3600 -timeout=5 -artifact_prefix=artifacts/
./fuzz-data work/data -max_len=260 -max_total_time=3600 -timeout=5 -artifact_prefix=artifacts/
```

The protocol target exercises TCP frame reception and direct server replies,
including truncated requests, using a fresh mapping and local socket pair per
input. No listening port, server process, or serial device is needed. Environments
that restrict sockets must allow local socket pairs. EOF and short timeouts bound
incomplete frames. Inputs are limited to the maximum ADU length. The seeds cover
reads, single/multiple writes, mask writes, write/read requests, and slave ID.
RTU framing/CRC, live TCP connection management, and proxying are outside this
target's coverage.

The data target checks bit packing and float round trips for all four byte orders.
It excludes non-finite float patterns from round-trip comparisons to avoid ABI
NaN canonicalization differences. The unit suite independently verifies byte order
fixtures; fuzz round trips alone cannot detect symmetric encoding mistakes.

Crashes and sanitizer failures stop execution and save reproducer files under
`artifacts/`. Replay a specific file with the corresponding binary:

```sh
./fuzz-protocol artifacts/crash-EXAMPLE -runs=1
```

Keep useful reproducers as regression seeds after diagnosing them. Fuzzing is
probabilistic: a successful smoke run does not establish the absence of bugs.
`make clean` removes binaries and preserves saved inputs and artifacts.

See the [LLVM libFuzzer documentation](https://www.llvm.org/docs/LibFuzzer.html)
for corpus minimization, parallel workers, and other runtime options.
