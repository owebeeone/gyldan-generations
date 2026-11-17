# Heap milestone validation

17 November 2026. This is the heap-backed development milestone which unblocks
downstream implementation before sealing. It is not full GEN acceptance or a
report of mapped-file validation. See [API.md](API.md) for the delivered scope.

## GCI results

All **75 CTest checks passed in Debug and Release** on all seven compiler and
architecture environments below. No capability skip was needed.

| Target | Compiler / execution | Debug | Release |
| --- | --- | --- | --- |
| rpi | GCC 14.2, native Debian ARM64 | Pass | Pass |
| win11-x64-ntfs | MSVC 19.44, Windows 11 x64 | Pass | Pass |
| win10-x64-ntfs | MSVC 19.33, Windows 10 x64 | Pass | Pass |
| macos-arm | Apple Clang 21, native ARM64 | Pass | Pass |
| macos-x86 | Apple Clang 21, Rosetta x86-64 on Apple Silicon | Pass | Pass |
| wsl-gcc | GCC 14.3, WSL x86-64 | Pass | Pass |
| wsl-clang | Clang 18.1.8, WSL x86-64 | Pass | Pass |

Clang AddressSanitizer and UndefinedBehaviorSanitizer also passed all 75 checks
through GCI's private wsl-clang-generations-asan profile. Timing results are not
performance claims.

The same source/dependency bundle was captured for the final ordinary runs and
sanitizer run, manifest:

`92caa20de04b666280b4b05a4d979be8865747a202ae7c17c9928542e0fa7afc`.

Controller evidence under the private `~/.gci/runs/` directory:

- Six ordinary targets: `20261117-112744-oyzswm8y/summary.json`.
- Pi: `20261117-112926-ue13dhn7/summary.json`.
- ASan/UBSan: `20261117-112744-4t7s99qt/summary.json`.

Pi was dispatched separately after an earlier run released its cache lock;
the final snapshots match. Reports retain per-target compiler identities,
logs, configuration outcomes and source manifests. Doc-only validation/link
updates followed these captures and naturally change a later source digest.

## What passed

- Store AllocationConformance and the exported GenerationModel over checked
  and unchecked heap stores, with the full test executable repeated under the
  other build-selected checking default.
- Zero creation, fixed copying and preserved padding, byte allocations and
  stored byte references, named allocation refusals and supported alignment.
- Stable retained snapshots, stored-reference use and cloning, root carry
  forward, empty commits and abandonment.
- Pointer canonical words, lock-free atomic load/store/exchange/CAS, unchanged
  words on refusal, null/space/header/unknown-segment cases, hash/order, compatible policy/type
  conversion and optional target rules.
- Uniform payload maximum through every supported alignment, rollover,
  zero-filled reuse and per-segment used-end restoration after rewind/abort.
- Hook and provider-preparation failure with retry, original provider
  exceptions through checked and unchecked following, moved publication,
  descriptor damage and named writer/lock misuse.
- Owned objects remaining writable after rollover, lease expiration on
  completion/rewind, published-holder refusal and prepared stored-field writes.
- Concurrent readers acquiring complete published roots, and low-level
  snapshots pinning the heap context after the original facade is destroyed.
- Successful checked reads performing no ordinary allocation, and identical
  canonical committed allocation-trace bytes despite differing abandoned work.
- A non-implicit-lifetime copy target explicitly constructed before cloning;
  the portable fixture deletes copy/move constructors while retaining a trivial
  copy assignment so all tested standard libraries classify it consistently.
- Actual radix-map integration over both policy forms: fixed-reference payloads,
  many entries, first-write replacement, older roots and removal.
- Source rules, independent public-header compilation, and multi-translation-
  unit source/installed consumers. Production code builds with warnings as errors.

Radix-map is a test-only dependency in these runs. The production target links
only base and store. The exported generations model suite itself does not
import gyldan-testing or provider counters.

## Related store compatibility fixes

Two small provider-header corrections were needed: WriteLease's member-slot
declaration must permit scalar payload leases to exist, and the existing
trivially-copyable memcpy route uses an explicit void destination to avoid GCC
class-memaccess rejection for an otherwise supported immovable class. The latter
changes no byte-copy operation or admissibility rule. Final generations runs
compile and exercise both fixes on every target.

The separate store regression matrix passed all 54 checks in Debug and Release
on the seven targets with the scalar-lease correction:
`20261117-111425-sgcwm47k/summary.json`, manifest
`1b87271565019809073ecc82937a7b6e9b0ab711b2d1882acfaea3c9c9632821`.
That capture preceded the later memcpy destination cast; the final generations
bundle above includes it.

## Remaining gates

Sealing is explicitly disabled, not silently simulated as complete. GEN-90
through GEN-96 seal dispatch/completion remains the last functional phase.
Mapped's native provider, typed read-only reopening, writable-view quarantine,
cross-process publication and engine/shared journal/recovery integration are
not established by these heap results. Object-table's downstream suites and
owner-root/rollover/abandonment fixtures are now exercised in its separate
[generations integration report](../../gyldan-object-table/dev-docs/GENERATIONS_INTEGRATION.md),
including all four table/base checking combinations. Those results do not
change this report's standalone 75-check count. Pointer-remapping and the full
native/failure matrix
remain part of provider integration. No complete logical-journal replay harness,
power-loss guarantee or memory/performance optimum is claimed.

GitHub Actions was neither run nor inspected. No scratch tree was mirrored,
and no source was committed or pushed by this implementation task.
