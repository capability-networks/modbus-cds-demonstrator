# Vendored dependencies

The source snapshots below are tracked with `git vendor`. The revision column
records the upstream commit from the corresponding `git-subtree-split` trailer.
The import column identifies the merge commit in this repository. Licence and
notice files in each dependency apply to that dependency, including any terms
for bundled components.

| Dependency and upstream source | Upstream revision | Import | Licence |
| --- | --- | --- | --- |
| [CHERIoT RTOS](https://github.com/CHERIoT-Platform/cheriot-rtos) | `3ba095f7fcf8f6cac982522b6fbbfac24a286fe4` | `d27de649` | [MIT](github.com/CHERIoT-Platform/cheriot-rtos/LICENSE) and [third-party notices](github.com/CHERIoT-Platform/cheriot-rtos/THIRD_PARTY_NOTICES.txt) |
| [CHERIoT Network Stack](https://github.com/CHERIoT-Platform/network-stack) | `bbb14743d7da5ca538e91e66984ee99526cdc657` | `a39f5242` | [MIT](github.com/CHERIoT-Platform/network-stack/LICENSE) and [third-party notices](github.com/CHERIoT-Platform/network-stack/THIRD_PARTY_NOTICES.txt) |
| [FreeRTOS+TCP](https://github.com/FreeRTOS/FreeRTOS-Plus-TCP) | `e512b5cc306b491893743ae2e151ccdf76f9b475` | `f6291f7e` | [MIT](github.com/FreeRTOS/FreeRTOS-Plus-TCP/LICENSE.md) |
| [magic_enum](https://github.com/Neargye/magic_enum) | `8f9f4afee78aa291b769be61e9ea622939bb983c` | `f74aa4cf` | [MIT](github.com/Neargye/magic_enum/LICENSE) |
| [Regorus](https://github.com/microsoft/regorus) | `2ee9ae17e17ae79d8f0b97cb576f624fc8acc0fd` (`regorus-v0.15.0`) | `12a4d4ff` | [MIT AND Apache-2.0 AND BSD-3-Clause](github.com/microsoft/regorus/LICENSE) |
| [libmodbus](https://github.com/stephane/libmodbus) | `a9b025d12289855490b10d77461c99e001abfc0f` | `824be681` | [LGPL-2.1-or-later](github.com/stephane/libmodbus/COPYING.LESSER) |
| [BearSSL](https://www.bearssl.org/git/BearSSL) | `7bea48e5e850ab4cafbe68d3765cdaba13a86d6f` | `bc932045` | [MIT](www.bearssl.org/git/BearSSL/LICENSE.txt) |

## Changes carried by this repository

- **CHERIoT RTOS** increases the KSZ8851-SPI Ethernet frame limit for VLAN
  traffic, links to the shared vendored copy of `magic_enum`, and removes the
  unused nested Microvium Git link. See `5fdaf606`, `7c3e6b05`, and `440c1ccd`.
- **CHERIoT Network Stack** parameterises stack compartment names and Ethernet
  and socket authority for independent enterprise and OT instances. It also
  carries build integration for those instances and the shared Ethernet
  driver, links to the vendored BearSSL and FreeRTOS+TCP trees, and removes
  the unused nested coreMQTT and coreSNTP Git links. See `a2d905d0`,
  `6a668941`, `55fa851d`, `ac237660`, `427ac165`, `32d6aebf`, and `440c1ccd`.
- **FreeRTOS+TCP** removes the nested FreeRTOS-Kernel and CMock Git links
  used by upstream tests and tooling. See `440c1ccd`.
- **libmodbus** adds the CHERIoT backend integration and timed receive support.
  See `ba4ac9a6`.
- **BearSSL, magic_enum, and Regorus** match their imported source trees.

The experimental Regorus policy uses the vendored Regorus source. Its Cargo
dependencies are pinned in the policy compartment's
[Cargo.lock](../src/cds/policy_rego/Cargo.lock).

## Updating a dependency

Run `git vendor list` from the repository root to inspect the tracked imports.
Use `git vendor update <name> <tag-or-commit>` to record an update. Check the
new upstream revision in the subtree metadata, review the local changes and
licence files, and update this inventory in the same pull request. Run the
firmware build and audit matrix for dependencies used by the default build.
