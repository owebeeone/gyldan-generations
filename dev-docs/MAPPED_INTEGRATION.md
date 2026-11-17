# Mapped provider checkpoint

17 November 2026. The mapped adapter now implements the selected provider
handshake: exact frozen extents, previsibility revocation, nonthrowing seal-job
dispatch, quarantine after abandoned protection, writer-entry refresh, readiness
capture and a separate unchecked admitted-address cache. Initial database image
construction and holder-prefix parsing remain owned by generations.

`SegmentView` now reports physical capacity, exact/provisional body end, tier,
segment number and known sealing metadata. The new `SealingProvider` concept
checks the callback signatures. Heap remains OS-free and advertises no durable
sealing; mapped supplies real Files/Catalog-backed sealing.

The shared provider suite runs pointer atomics/identity, alignment, deterministic
rewind/reuse, frozen-candidate retry, retained lifetime and concurrent whole
publication on heap and native mapped worlds, in both checking forms. Existing
heap and default-unchecked regressions also remain enabled.

The final standalone generations run passed 87 checks in Debug and Release on
WSL GCC, Windows 11 MSVC, native ARM macOS and Pi:
`~/.gci/runs/20261117-134932-jmnqq_pf`, source bundle `f070137acc55`.
Mapped's full native filesystem/compiler matrix and sanitizer evidence are
recorded in [its validation report](../../gyldan-mapped/dev-docs/VALIDATION.md).

Shared may proceed against [the integration handoff](../../gyldan-mapped/dev-docs/SHARED_HANDOFF.md).
The older heap-only validation report is historical evidence; its statement
that mapped integration remains pending is superseded by this checkpoint.
Engine/Shared journal/recovery composition and physical device power-cut
acceptance remain separate integration obligations.

The Shared root-format extension adds opaque `PublicationAddress`,
`Snapshot::address`/`at_address`, configurable bootstrap body start, and
`SegmentView::body_start` for a mapped root whose first 8192 bytes are control.
Pointer/holder bounds use the provider's body start. Heap retains its 4096-byte
body start. Mapped never decodes generations' private pointer or descriptor format.

Publication now prepares its return `Snapshot` before revocation and the caller's
durability hook. `GenerationStore::publish` returns that cached, nonthrowing copy;
it does not call `latest` or perform provider admission after visibility.
An optional `Space::prepare_head` hook prepares Mapped's opaque head before the
durability hook; it must not expose a newer head until `publication.store`.
The post-hook admission failure regression passed MSVC 19.33, MSVC 19.44 and
WSL GCC Debug/Release via GCI run `20261117-151235-9b6b3rgt`, source
`69c682144b1b`. Statically always-throwing test lambdas can cause MSVC C4702
under `/W4 /WX`; runtime-controlled fault injection tests the real failure path
without suppressing warnings or changing the production Hook API.

The final standalone checkpoint passed **93 checks per Debug/Release mode on
all seven compiler/architecture profiles**: Pi, Windows 10/11, WSL GCC/Clang,
native ARM Mac and Rosetta x86-64 Mac. Report
`~/.gci/runs/20261117-160917-ysmbax_s`, bundle `f312d58773df`.
This includes the optional `Space::writer_snapshot<Check>` owner-entry hook
used by Mapped's current-replay gate. Heap's normal `latest()` path and both
checking policies remain covered. Mapped's public current capture stays gated;
the owner hook does not change a reader context's access mode.
