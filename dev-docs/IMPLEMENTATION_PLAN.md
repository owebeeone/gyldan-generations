# Generations phased implementation plan

17 November 2026. Plan only: no implementation or passing tests are claimed.
[REQUIREMENTS.md](REQUIREMENTS.md) governs behavior;
[DESIGN.md](DESIGN.md) supplies the current design and integration gates.

## Order and boundaries

Implement generations on heap segments first. Mapped consumes generations'
segment-space contract, so a complete mapped implementation is not a
prerequisite for the isolated generations build. Agree the shared format and
provider boundaries early, then use the same exported tests when mapped is
available. Keep dependencies one-way: generations uses store/base; mapped uses
generations and its file-layer providers.

Sealing can be the **last functional phase**, but its inputs cannot be left
until then. Track exact retained used ends from the allocator's first version,
make rewind/abandonment restore them, and reserve the publication lifecycle
boundary from the start. Before the sealing phase, builds are development
milestones and must not claim full GEN-90 through GEN-96 compliance or native
database readiness. Physical truncation and automatic larger segments remain
deferred, not work for the final sealing phase.

Stay close to the newer MacBook probe's allocator, generation descriptor,
snapshot and writer structure. Selectively adapt the older pointer code for
big-endian atomics, address lookup, identity, hashing and policy behavior.
Do not import its downward-tier permission or its file/collection architecture.
Scratch material remains reference material; do not mirror scratch into scratch.

## Phase 1: Freeze the minimum provider and layout contracts

- Select semantic types, per-tier space identity, segment numbering, common
  size unit/default, header boundaries, descriptor layout and external
  publication-word location. Preserve the required sixteen opaque roots.
- Select address-table routing that permits heap and mapped spaces in one
  process with bounded lookup; leave the concrete tables substitutable.
- Specify fallible demand attachment and first-use admission through the space
  provider, including exception propagation in unchecked code.
- Identify the lawful C++ lifetime/construction route for stored objects,
  noncopyable reference fields and pointer atomics. Run an isolated heap
  feasibility fixture; make persisted read-only reopening a named mapped
  integration gate rather than claiming a heap test proves it.
- Specify writer preparation, retry, mutable-access revocation and the later
  post-publication seal notification. No generations-owned file or OS calls.

Exit: a small fake-space fixture and explicit provider/layout choices, with
remaining mapped-owned proof obligations identified. Do not require mapped's
whole implementation to settle these contracts.

## Phase 2: Pointers and whole heap segments

- Implement stored/runtime segment pointers, canonical big-endian atomic
  operations, named type changes, cross-policy comparisons, hash and null rules.
- Use the older pointer mechanism as a reference while enforcing same-space
  and same-tier targets; reject crossing tiers in either direction.
- Implement whole fixed-capacity heap segments, direct segment indexing,
  bounded source-address registration and alignment through 4096 bytes.
- Supply the nonwaiting heap writer lock with a copyable name; it takes no
  filesystem path or OS lock.
- Use fake providers to test relocation, missing segments, pointer-specific
  rules and fallible first-use admission. Successful admitted reads allocate
  no memory and construct no diagnostic text.

Exit: golden pointer bytes, lock-free atomic assertions and tests of pointer
faults/unchanged words on refusal in both checking forms. Export these scenarios
for a mapped world rather than embedding mapped dependencies in the heap tests.

## Phase 3: Deterministic allocation and rollback bookkeeping

- Adapt the probe's bump-allocation and rollover algorithm to one configured
  fixed capacity per tier. Remove physical growth and automatic larger segments.
- Declare one configured payload maximum that fits every supported alignment.
  Refuse oversize requests before changing the mark, extents or segment state.
- Zero actual allocations, required metadata and alignment padding; do not
  scrub entire unused segment bodies on creation, rewind or abandonment.
- Track each segment's exact retained used end, including allocation metadata,
  padding and later descriptors. This is required preparation for sealing.
- Restore mark and retained ends on rewind/abandonment. Retain and reuse
  same-capacity segments created by abandoned work; do not delete/recreate them.
- Translate allocation failures to the existing named store reasons.

Exit: deterministic clean/retry allocation traces, all supported alignments,
atomic refusals, cross-rollover rewind and retained-segment reuse tests. Compare
used-end ledgers even though seal notifications are not implemented yet.

## Phase 4: Generations, snapshots and writer lifecycle

- Adapt descriptor chains, root carry-forward and acquire/release publication.
  Remove object-ID allocation from generations: object-table owns that state.
- Validate descriptor bytes in both checking forms; use shared base damage
  reasons and preserve original provider attachment/integrity exceptions.
- Keep publication outside segments. Build descriptors above the allocation
  floor and below the generation's final mark, with canonical big-endian fields.
- Implement acquired lock modes and genuinely borrowed already-held locks.
  Reject closed-commit and writer misuse by named reasons.
- Preserve the before-visible hook, publication-moved check and retryable
  failure. Freeze the candidate before the hook; retry without allocating a
  second descriptor or changing its facts. The final release store is no-fail.
- Implement access epochs and provider preparation/revocation boundaries now;
  heap provides logical checks. Seal dispatch remains inactive until phase 7.

Exit: old snapshots remain unchanged, empty commits allocate only their
descriptor, failed hooks publish nothing and can retry, abandoned commits are
invisible, and mutable leases expire at the required boundaries. No shared
reader registration or reader lock is introduced.

## Phase 5: AllocationStore binding and downstream heap integration

- Expose transaction-aware fixed references, stored fixed references, byte
  allocation, current store leases and lawful object construction/cloning.
- Keep low-level pointer following separate from transaction-aware checked
  ownership and generation-bound access. Unchecked fixed-reference behavior
  follows GEN-17 without suppressing provider failures.
- Run store AllocationStore conformance over heap in both checking forms.
- Export world-parameterized generations tests without depending on provider
  counters or private heap internals. Keep counter/failure diagnostics local.
- Run object-table's reusable suite when available; validate first-write copies,
  repeated writes after rollover, abandonment and retained snapshots without
  adding an object-table production dependency to generations.

Exit: usable isolated header-only package over base/store, consumer/header/source
checks and model/conformance results. This is a heap milestone, not complete
mapped or sealing acceptance.

## Phase 6: Mapped provider integration

**Downstream development milestone:** phases 1–5 are the current implementation
delivery. Publish the usable heap-backed AllocationStore API, provider contract,
exported tests and validation evidence at that point so object-table, engine,
memory and mapped development can proceed. Neither phases 6–7 nor durable seal
completion is a prerequisite for those development builds. State explicitly
that this milestone omits sealing and file-backed acceptance; do not advertise
full production compliance. The following phases remain scheduled work.

Mapped can be developed against the selected contracts while phases 2–5
progress; its integration gate follows the heap milestone.

- Instantiate the same pointer/allocation/generation worlds on mapped's real
  fixed-capacity segment files and external publication word.
- Close typed access/lifetime behavior for persisted bytes reopened at another
  address, read-only and in a fresh process, without constructors changing
  stored bytes. Verify exact before/after bytes as well as runtime behavior.
- Test demand attachment, mapped-but-unverified admission, original I/O and
  integrity failures, and bounded subsequent reads in both checking forms.
- Verify acquired/borrowed exclusion and writable-view preparation/revocation
  through mapped/files, including safe retry or quarantined failed sessions.
- Check multi-segment retained-file reuse, independent tiers and real
  cross-process publication. Coordinate engine/shared journal outcomes without
  putting journal or model knowledge into generations.

Exit: provider contract and publication preparation are exercised on actual
files. Sealing is still a clearly identified remaining functional gate.

## Phase 7: Sealing, last functional change

- At publication, logically seal every segment wholly below the final published
  mark's segment; do not seal during allocation rollover.
- Freeze each newly sealed segment's exact retained used end and original
  sealing generation before publication. After the release store, notify the
  provider using those facts. Post-publication notification/completion cannot
  turn a committed generation into an ordinary failed commit.
- Let the provider finish durable seal records asynchronously if supported.
  Retry/replay must preserve the original extent and generation; never infer
  the extent from capacity or the largest speculative address written.
- Enforce immutable sealed bodies while permitting provider-owned header seal
  completion. Keep full physical capacity and all historical allocations.
- Test partial tails, descriptor placement, failure before visibility,
  rewind/abandonment after rollover and repeated mutation before publication.
  The earlier used-end ledger tests now drive seal-notification assertions.

Exit: GEN-90 through GEN-96 pass on heap and mapped, including exact extents and
recovery/retry facts. No physical trimming, resizing or reclamation is added.

## Final validation and acceptance

Use GCI to run supported compiler/architecture platforms in parallel, Debug and
Release, plus appropriate separate sanitizer runs. Build both checking defaults
and exercise checked/unchecked forms side by side. Keep source and installed
consumer checks, allocation-free hot-read checks and deterministic byte replay.
Do not run or inspect GitHub Actions for this work.

Record each phase's delivered scope and tests. Full readiness additionally
requires mapped's exported-suite results and engine/shared publication/replay
integration; passing heap tests alone is not evidence for those properties.
The plan establishes order only and does not authorize changing requirements
or sibling provider contracts without coordination.

## 17 November mapped integration update

The provider handshake, exact-extent preparation/dispatch, writer-entry refresh,
readiness capture, native retry/quarantine, initial image and holder-index
boundaries are implemented. Shared provider tests now run on heap and mapped
worlds. See gyldan-mapped/dev-docs/API.md and VALIDATION.md for the selected
interfaces and executed native matrix. Engine/Shared journal recovery and
physical device power-cut acceptance are not claimed by these tests.
