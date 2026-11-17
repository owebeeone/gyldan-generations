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
