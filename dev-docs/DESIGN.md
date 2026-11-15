# gyldan-generations design

Status: 16 November 2026. Design proposal for implementation, not a report of
implemented or tested behavior. [Requirements](REQUIREMENTS.md) remain
authoritative. The sealing conflict in [the coordination section](#required-coordination)
must be resolved before claiming the generation store meets every requirement.
Cross-repository agreements and the unresolved S-01 gate are recorded in
[dependency contracts](../../dev-docs/DEPENDENCY_CONTRACTS.md).

## Responsibility and scope

This repository supplies the allocation-only store on which Gyldan runs:
position-independent segment pointers, aligned deterministic allocation,
immutable generation descriptors, snapshot acquisition, writer lifecycle and
heap segments. All components are header templates. It defines the contracts
implemented by the file-backed segment space; it contains no file, mapping,
operating-system or model operation.

Production dependencies are [gyldan-base](../../gyldan-base/dev-docs/REQUIREMENTS.md)
for semantic quantities, fixed-order fields and errors, and
[gyldan-store](../../gyldan-store/dev-docs/REQUIREMENTS.md) for `AllocationStore`
and transaction-aware fixed references. Tests use GoogleTest and
[gyldan-testing](../../gyldan-testing/dev-docs/REQUIREMENTS.md). These test
dependencies do not become production dependencies.

[gyldan-mapped](../../gyldan-mapped/dev-docs/REQUIREMENTS.md) implements the
segment-space contract. The engine and memory assembly consume generations;
the object table consumes the allocation-store abstraction, without depending
on this repository. Copied-object identity, durable records, recovery,
cross-process replacement notification, reclamation and model roots' meanings
belong elsewhere. Named roots are deliberately not added to gyldan-store.

An implementation agent may change this repository's headers, tests and local
build/documentation files when implementation is authorized. Changing a
provider, mapped format, sibling implementation or external dependency requires
separate coordination. This task changes documentation only.

## Contracts and semantic types

The following names are proposed. The required semantics, ownership and failure
boundaries are the part consumers can rely on during design.

| Contract | Meaning and owner |
| --- | --- |
| `SegmentSpace` | Fixed indexed segment views for one independently committed tier. A view gives the body bounds, tier, mapping base and sealing state. |
| `WritableSpace` | Creates a whole configured-size segment and performs provider-owned sealing. No resize operation exists. |
| `DatabaseSpace` | Adds an externally located publication word and stable space identity. |
| `AddressTable` | Resolves an address to an immutable segment registration in bounded time; supplied separately by heap or mapped space. |
| `WriterExclusion` | Acquires exclusive writer ownership without waiting, fails by a named reason, releases through RAII. The caller supplies the actual primitive. |
| Writer-phase provider policy | Grants transaction-writable views under writer ownership, performs fallible protection/revoke preparation before durability, and invalidates views before writer ownership is released. Heap supplies logical checks; mapped supplies OS protection through files. Exact policy spelling is proposed. |
| `AllocationStore` binding | `transaction` is an open commit; `published` is a snapshot; fixed references wrap segment pointers and enforce store access through the supplied transaction. |
| `TierLinkResolver` | Supplied by the assembly; resolves a distinct lower-tier link to exactly one immutable lower snapshot. It is not consulted for ordinary pointer following. |

`SegmentNumber`, `GenerationNumber`, `Tier`, `RootSlot`, `SpaceIdentity` and
`AllocationMark` belong here. Sizes, offsets and alignments come from base.
Use typed iteration and checked arithmetic; do not expose bare integer
parameters or a public raw representation merely for convenience. Tests use
narrow generation/segment representations to reach exhaustion; the production
stored segment number is 16 bits and the offset 48 bits.

A space is a stable lifetime object for one open tier. One database open can
aggregate many such spaces. A runtime pointer includes the space identity as
well as segment and offset. Equality and ordering use semantic identity and
coordinates, never process address order. Ordinary stored pointers omit the
identity because the segment that contains them supplies it.

The proposed namespace for segment numbers is tier-local. This avoids a global
counter whose allocation order would depend on other writers' timing. The
mapped owner must implement lookup as a selected tier-space's direct segment
table even when one database open holds several tiers. Database identity,
tier and open lifetime distinguish otherwise identical coordinates.

### Store access and low-level pointer access

There are two deliberately distinct interfaces:

- A low-level segment pointer denotes one fixed location. A stored pointer
  discovers its own space through its address and can be followed without a
  transaction. It cannot select a copied version and cannot prove a reader's
  generation bound without a snapshot.
- `fixed_ref<T>` and `stored_fixed_ref<T>` implement gyldan-store's interface.
  Every dereference, assignment and clear receives a transaction or published
  snapshot. Checked operations prove both location validity and the supplied
  transaction's visibility/ownership. Structures receive this interface.

Use the store design's policy-neutral access leases/callbacks for checked
mutable access. A lease validates the commit owner and live epoch on each
supported access. The proposed raw `T*`/`T&` examples in the requirements do
not permit detecting an arbitrary C++ alias used after commit; aliases must
not escape the callback. Compile-time API checks and source checks enforce
that boundary, rather than claiming software can intercept arbitrary writes.

A snapshot owns a lifetime pin on its open space's mappings, not a registration
in shared memory. Copying a snapshot changes only process-private lifetime
state. Ordinary pointers and references borrow that lifetime and cannot outlive
it. No segment is reclaimed or unmapped while a snapshot or live operation of
that open can use it. Forced replacement is reported by the mapped assembly;
this repository never retargets a pinned snapshot.

## Header and module plan

| Proposed header | Responsibility |
| --- | --- |
| `types.h` | Semantic coordinates, marks, root slots and state enums. |
| `segment_space.h` | Space, publication, address registration and exclusion concepts. |
| `segment_pointer.h` | Stored/runtime pointer forms, private word codec, atomic operations and policies. |
| `fixed_reference.h` | Transaction-aware `AllocationStore` binding and access leases. |
| `allocation.h` | Aligned bump allocation, provisional marks, rewind and deterministic layout. |
| `generation.h` | Descriptor encoding, root slots, snapshots and historical traversal. |
| `writer.h` | Exclusion lifecycle, one open commit, prepare/hook/publication and abandonment. |
| `tier_link.h` | Distinct lower-tier link record and resolver contract. |
| `heap_segments.h` | Whole heap segments, direct index, address registration and sealing stand-in. |
| `conformance/` | Typed tests exported for mapped's file-backed worlds. |

These are cohesive boundaries, not required filenames. No header names a file
API or a model type. Separate checked and unchecked policies through template
parameters and braced `if constexpr`; no preprocessor conditional selects a
platform. There is no platform implementation in this repository.

## Representation and pointer following

The one stored pointer word is big-endian: segment in the high 16 bits, offset
in the low 48 bits; zero is null. A non-null offset must be outside the segment
header and satisfy type alignment. Keep packing, byte swapping and atomics
private to this type. Copy/move construction and assignment are deleted because
moving its bytes into another space changes their meaning. Its default
construction writes nothing; zero-filled storage already denotes null.

All word loads, stores, exchanges and compare-exchanges operate atomically on
the encoded 64-bit word. Assert lock-free 64-bit atomic support and the
required alignment at compile time. Compare-exchange translates its expected
value back to a runtime pointer on failure. Null assignment still checks that
the containing object is writable when made through the store interface.
Generations owns the lifetime-start and typed-access mechanism for its
allocation/mapping binding. Base supplies admissibility, field schemas and
encoding only; it supplies no construction or mapping-lifetime helper. Use
gyldan-store's proposed `ObjectLayout<T>` initialization/field protocol to
establish new objects and access their fields. Do not infer from `StoreObject`
that `memcpy`, a cast or a deleted copy constructor can start every required
C++ lifetime.

Before fixing this binding's implementation, generations must perform an
isolated feasibility check and write a lifetime argument for the chosen C++
mechanism. Cover fresh aligned allocation, zero-filled initialization,
noncopyable stored-reference members, pointer atomics and reopening persisted
bytes in a new mapping and a fresh process. Reopening read-only data must start
or establish valid typed access without writing constructors into persisted
bytes. Check exact before/after bytes and supported-compiler behavior;
sanitizer success supplements but does not prove the language-level argument.
If a required field cannot be used legally through that mechanism, the store
binding must use a lawful field/byte access representation or report the
specific unresolved constraint. It must not invent a base API, bypass the
admissibility rule or silently raise the language baseline. Mapped supplies
the mapping fixture, while generations owns this proof and implementation.

Following a stored pointer performs source-address registration lookup,
decodes the word, loads the target segment base from the selected space's
fixed index, and adds the offset. The provider address table may not be a
sorted vector, tree or size-dependent hash lookup. Heap's implementation can
use a bounded-depth address radix with preinstalled leaves, while mapped's
required slice-indexed table remains its responsibility. The target segment
index has the fixed capacity implied by the 16-bit segment field.

The hot runtime-pointer path already has its space and uses one indexed base
load and addition. GEN-23's cost describes this resolved hot path; a stored
pointer necessarily also performs GEN-13's source-address lookup and an
atomic word load. No successful validation constructs an error string or
allocates. Cold attachment of a newly published mapped segment is separated
from this path: the mapped assembly prepares the snapshot's segment views
before exposing it for store operations. The mapped author must resolve the
literal interaction between MAP-15 lazy attachment and the allocation-free
store/pointer requirement; a successful hot follow cannot hide a file open.

Checked validation follows a fixed sequence: null semantics, known segment,
representable nonzero offset, body bounds including full object extent,
alignment, same-space/same-tier rule, optional pointer-specific rule, then
snapshot mark or live commit ownership. Subtraction-based extent checks avoid
integer wrap-around. Errors carry `PointerFault` values; the enum must include
separate reasons for sealed target and invalid transaction/lifetime where the
store error family does not already own them. Text is built only on failure.

Because low-level pointers have no snapshot argument, their `load()` validates
physical bounds and tier legality only. The generation-bound refusal in GEN-20
is enforced by the transaction-aware fixed reference and snapshot resolver.
Allowing low-level access to bypass this wrapper is not a valid structure API.

## Allocation and unpublished state

The configured segment size, first-object offset, allocation metadata layout,
root-slot count and alignment policy form a format/layout configuration. Live
apply and replay use exactly the same configuration. A requested object must
fit wholly within one segment body; an oversized request fails with a named
allocation error before the frontier changes. Large data is represented by
caller-owned chunk structures, not spanning pointers.

For an allocation, compute the checked aligned position at or beyond the
current mark, reserving any fixed-reference metadata prefix, then its end.
If it fits, zero the prefix, payload and deterministic alignment gap before
initialization. If it does not fit, close the current allocation frontier and
start at the next segment's first-object position. Never choose a segment by
an address, free-list traversal, hash order, wall clock or thread timing.
Segment-number exhaustion and offset overflow are explicit errors.

The checked store binding keeps immutable allocation metadata sufficient for
object extent, type, creating generation and ownership validation. Its exact
prefix encoding is private to this binding and versioned with the layout.
Unchecked bindings must preserve the same allocation sequence/bytes when
deterministic comparison is required; checks can disappear, persisted metadata
must not silently change between policies.

The open commit has its base snapshot, next generation number, current mark,
candidate roots, live epoch and a sequence of allocations/frontier crossings.
It can write only its own allocation ranges. Its published base prefix is
read-only even if physically in the same currently writable segment. The
allocation ledger is writer-private; persisted checks never rely on another
process's addresses or private containers.

`rewind(mark)` accepts only a mark produced by this live commit, no earlier
than its base mark. Its private mark token captures the fixed root array.
Rewind invalidates leases/references into discarded ranges, restores that root
array, and discards allocations and provisional crossings above the mark.
Reused ranges are zeroed before initialization. A small runtime mark token may
carry the commit epoch so a stale mark cannot rewind a different commit;
the persisted `AllocationMark` remains only coordinates.

Initialization is a staged operation: allocation failure or initializer
failure yields no published reference. The failed allocation can be rewound
only while no later allocation/root refers to it. Higher structures should
prepare all potentially failing allocations/checks before no-throw field
installation, as defined by gyldan-store; this repository does not add generic
nested transactions to that interface.

## Generation descriptors and publication

A descriptor is stored in the same tier as its state. Its versioned layout
contains the generation number, previous descriptor pointer, final allocation
mark, fixed root-slot array and an optional distinct tier-link record. Every
padding/reserved byte is zero. Its final allocation mark includes the
descriptor itself. Root count is fixed by the space configuration; root slot
meaning belongs to the engine, never to this repository.

Bootstrap creates the first whole segment, a zero-root descriptor and its
publication word before returning a usable space. There is always one valid
published generation. Generation numbers advance exactly once per published
descriptor; failed or abandoned commits do not consume one. History follows
the immutable previous chain; lookup of an old generation may be linear in
generation distance, unlike ordinary current reads.

A writer owns one tier's exclusion. `for_life` acquires it when the writer is
constructed; `on_demand` requires explicit hold/release. A refused acquire
changes no writer state. Releasing while a commit is live is refused. Begin
reads the latest publication only after ownership is held, checks there is no
other open commit, and seeds its roots from that generation.

Writer-phase access is a provider capability in addition to the requirements'
minimal proposed space concepts. Only the held writer may request writable
views, and only for its unpublished ranges. Mapped opens keep segment mappings
read-only when idle; a writer grants temporary writable access through this
policy. Heap implements the same lifecycle with logical ownership checks.
Generations makes no protection or operating-system call itself.

The publish state machine is:

1. **Build:** allocate and initialize all state; validate roots and ownership.
2. **Prepare:** reserve and finalize the descriptor and all publication-related
   storage, including any provider notification entry. Compute the final mark.
   Stop all mutation and invoke the provider's fallible preparation to revoke
   every temporary writable segment view and prepare freeze/notification state.
   Perform protection changes, validation and other fallible lifecycle work
   here, before durability. No later allocating or mutating operation is allowed.
3. **Before-visible hook:** call the supplied collaborator while exclusion is
   still held. It makes the logical change durable or reports failure. It must
   not modify the frozen descriptor, move the frontier or publish anything.
4. **Visible:** finalize only the already-prepared logical freeze state, then
   one release store installs the descriptor pointer in the separate publication
   word. This step is non-throwing and allocates nothing. It performs no provider
   protection change, I/O, mapping operation or other fallible provider work.
5. **Finish:** invalidate mutable leases, retire the commit, and notify the
   provider of committed frontier crossings for asynchronous sealing under the
   proposed resolution below. No fallible bookkeeping may retroactively turn
   a successful publication into an ordinary failed commit. The provider can
   reconstruct missed seal notifications from published frontiers after a
   process exit; the in-process queue is not a durability authority.

Journal cursors required by ENG-33 must be known before descriptor freeze.
The engine/shared journal adapter therefore reserves a deterministic append
result or prepares a commit ticket before this hook, then uses the hook only
to complete its durable write. An API that first invents the stored journal
mark after the descriptor has frozen is incompatible and must be reconciled
by the provider owners. Generation code never interprets a journal cursor.

An exception from the hook leaves the publication word unchanged. The caller
classifies definite failure versus unknown durable outcome. On definite
failure the commit can be abandoned and storage reused. On unknown outcome
the containing engine/assembly poisons further writing until reopening; it
must not call ordinary rollback and continue. Generations has a writer state
for this refusal but does not discover durable truth itself.

Abandonment also revokes temporary writable mappings before releasing writer
ownership. Only a proven not-committed outcome permits discarded ranges to
become writable again for reuse; that permission is established on the next
write phase while exclusion is held. If preparation or revoke fails, poison
the session and invalidate its leases. Do not release exclusion while that
session still exposes usable writable mappings. The assembly/provider must
retain or quarantine ownership until safe teardown; a destructor must not
silently unlock the failed session with writable aliases remaining.

No ordinary failure is expected after the durable hook succeeds and before
the release store. If a provider lifecycle fault nevertheless occurs after a
known durable result, preserve that result, poison the session and require
recovery/reopen. It cannot be treated as a not-committed rollback or used to
reuse the candidate's bytes. A post-publication failure likewise cannot revoke
the committed generation. Shared owns the caller-visible outcome and recovery;
generations records the phase and refuses further writes.

A reader acquires the publication word once and retains that descriptor. It
does not register in shared memory, take the writer lock or sample live roots
again halfway through an operation. Checked fixed references compare their
extent against that descriptor's allocation mark. Acquiring a newer snapshot
does not alter earlier ones. The publication word lives outside every segment
that can be sealed.

## Sealing and the requirement conflict

The literal conjunction of the existing rules is not implementable for the
required general store interface:

- GEN-90 forbids writing an earlier segment and GEN-91 seals it at rollover;
  GEN-92 makes that irreversible.
- STORE-21 and TABLE-22 require a copied object's second writable request in
  the same transaction to return the same copy. That copy may be in a segment
  passed by a later allocation. Recopying it would violate those rules.
- GEN-34 and GEN-64 require rewind and reuse after abandonment. An open commit
  can roll over a segment containing a published prefix and an unpublished
  suffix. Reusing that suffix after sealing would write a sealed segment.

The minimal counterexample is: copy object A; allocate until the frontier
rolls to the next segment; modify A again; then abandon and retry. Immediate
irreversible sealing cannot satisfy both the same-copy and reuse guarantees.
Private staging or retrying in another segment changes the literal allocation
and sealing semantics; it is not a hidden solution.

**Proposed clarification, requiring owner acceptance:** one frontier segment
receives new allocations; rollover records a deterministic candidate boundary.
All unpublished allocations of the live commit remain writable through their
leases during construction, including after rollover. Preparation ends mutation
and revokes writable mappings before the durable hook. Completed segments become
irrevocably closed only when their enclosing generation is published. Provider sealing then proceeds
asynchronously, consistent with MAP-26. Abandonment drops candidate boundaries
and reuses the unpublished suffix without unsealing a committed segment.

For each irrevocably closed segment the provider makes canonical contents
durable, writes a checked seal record, makes that record durable, and maps it
read-only. These are provider operations; generations never implements them.
The heap provider changes to the equivalent logical sealed state. Already
published bytes never change at any stage. The segment containing the final
allocation mark stays open for the next commit. A provider's later seal failure
leaves the segment unsealed, does not revoke a durable committed generation,
and is reported to the assembly for recovery policy.

This proposal preserves the allocation-determined seal boundary, deterministic
replay and immutable published data. It changes the timing and wording of
GEN-90/GEN-91, so these requirements are **not claimed satisfied** until the
conflict is resolved. Do not implement synchronous seal-at-rollover first and
discover the contradiction only during integration.

Async sealing also permits more than one unsealed completed segment, either
from a single large transaction or a slower sealer. Consequently this design
does not claim SHR-47's one-unsealed-segment recovery bound. The S-01 ledger
records that additional conflict with MAP-26: satisfying the bound needs a
demonstrated protocol or an explicit requirement choice about waiting/backlog.
No arbitrary transaction-size cap or hidden synchronous wait is introduced.

## Independent tiers

All ordinary stored pointers remain within their source tier. The check is
performed before assigning/exchanging a pointer, including from a runtime
pointer associated with another open. A structure never spans tiers. The
optional pointer-specific rule can further restrict targets; no default
earlier-address-only rule is imposed because objects in one open transaction
may legitimately refer to allocations made later in that transaction.

The proposed special `TierLink` stores lower-space identity, lower tier,
generation number and a descriptor locator. It is a distinct plain record,
not a `StoredSegmentPtr` with an exception to ordinary checks. The resolver
checks a strictly downward relation, matches identity and generation, and
returns a pinned snapshot. A missing or mismatched target is a named refusal.
No cross-tier reference count or mutation keeps the lower tier alive. The
assembly owns the lifetime of available spaces; physical reclamation is out
of scope.

This link denotes one published lower state and remains immutable with its
descriptor. For an engine overlay that reads its parent as it is now, the
engine/assembly captures the current lower snapshot once per operation and
passes a view of pinned snapshots. It does not rewrite the child descriptor
when the parent changes. A fixed handle pins that entire view, not only the
top tier. Copy-on-write children retain the creation-time lower snapshot.
The engine owns overlay semantics; generations owns the safety of each
selected immutable snapshot.

## Heap space and exported test worlds

Heap segments allocate their full configured size and required alignment once.
No segment moves or resizes. Creation installs a stable segment record in a
direct number index and in the heap address table before pointers become
visible. A failed creation leaves neither a discoverable partial segment nor
an advanced allocation mark. Segment and registration destruction happens
only after the open lifetime has ended.

The heap header reserves the same logical header/body bounds and metadata
layout required by the chosen mapped format, supplied through a format traits
contract. It need not invent catalog fields or depend on catalog code. The
mapped/heap conformance fixture supplies the same layout constants and checks
matching offsets. Heap sealing checks writes through the store's checked
lease; it does not pretend to provide OS page protection.

Export typed tests over a world with space factory, writer exclusion,
publication access, failure injection and address-layout controls. Heap runs
every generations test here. Mapped instantiates the suite on real segment
files and supplies its extra process, durability and mapping tests. An
in-memory fake file cannot validate real mapping or interprocess atomics.

## Requirement coverage and acceptance checks

| Requirements | Design and decisive acceptance check |
| --- | --- |
| GEN-1, GEN-2, GEN-3, GEN-4 | Compile public headers with only base/store and a tiny fake space/exclusion; run store's AllocationStore suite on heap. Inspect include/dependency graph for OS/model leakage. |
| GEN-10, GEN-11, GEN-12, GEN-15, GEN-16 | Golden 16:48 words, zero-null, runtime/stored round trips, deleted copy operations, remapped bases and distinct spaces with equal coordinates. Check forbidden zero/header targets. |
| GEN-13, GEN-18 | Heap and mapped register source ranges; test first/last slice boundaries and two opens with equal segment numbers; instrument bounded lookup counts. |
| GEN-14 | Compile-time size/alignment/lock-free assertions; stress concurrent encoded loads/stores/exchange/CAS and verify whole coordinates with correct expected updates. Real interprocess variant is run by mapped. |
| GEN-17, GEN-20, GEN-21 | Provoke unknown segment, header, extent overflow, alignment, beyond-generation, tier and published-write errors; assert named reason rather than message. Low-level and transaction-aware checks are tested separately. |
| GEN-22, GEN-23 | Allocation counter and formatting hooks remain untouched on warmed successful follow; inspect optimized hot resolve to ensure fixed indexed base lookup, no size-dependent search. Cold mapped attachment is a separate integration gate. |
| GEN-30, GEN-31, GEN-32, GEN-33 | Small segments force exact rollover, padding and eight-byte-minimum alignment; same calls under different base addresses yield identical canonical bytes and unchanged published prefix. |
| GEN-34, GEN-35, GEN-36 | Rewind valid and stale marks, whole fixed-size creation, no segment destruction while snapshots live, repeated abort/retry equal to clean execution. Cross-rollover case is gated by the sealing clarification. |
| GEN-40, GEN-41, GEN-42, GEN-43 | Golden descriptor layout including final mark, all root slots, prior pointer and initial generation; poison unknown padding; reject invalid roots before hook. |
| GEN-44, GEN-45 | Reader stress sees only complete before/after root sets; publication storage is outside segment ranges and remains writable after all old segments seal. |
| GEN-50, GEN-51, GEN-52, GEN-53 | Hold old snapshots across many publications; assert no shared writes or lock acquisition by readers; walk history and refuse a later allocation through an old snapshot. |
| GEN-60, GEN-61, GEN-62 | Both lock modes, refused second writer, explicit hold/release misuse, nested begin refusal, newest generation sampled only after acquire. Run per-tier independent writers in assembly integration. |
| GEN-63, GEN-64, GEN-65 | Failure at every allocation and hook step leaves publication/roots unchanged; unknown outcome poisons writer; forbidden published writes and expired leases fail. Verify normal abort/retry byte equality and cross-rollover conflict regression. |
| GEN-70, GEN-71, GEN-72 | Two tiers commit independently; reject ordinary pointers both upward and downward, including null replacement of a published holder; structures remain tier-local. |
| GEN-73, GEN-74 | Resolve a downward immutable link, reject missing/foreign/upward/cyclic links, add a test-only tighter pointer rule, prove lower bytes unaffected by upper changes. |
| GEN-80, GEN-81, GEN-82 | Heap/mapped worlds share body bounds, bytes and pointer faults; checked heap sealed-write refusal; mapped reruns all exported tests and supplies page-protection tests. |
| GEN-90, GEN-91, GEN-92, GEN-93, GEN-94 | Allocation/seal event traces are deterministic; provider owns durable seal protocol. Include copy-A/rollover/modify-A/abort counterexample. Literal GEN-90/91 remain a documented contract conflict pending clarification. |

Additional checks cover integer exhaustion with narrow types, failure to
register a segment, no reference returned after initialization failure, and
roots pointing into rewound allocations. Replay fixtures compare complete
canonical headers and bodies under two different virtual layouts; excluded
provider-local root-file boot/process fields are explicitly outside that byte
comparison. Checks do not silently compare only user payloads.

Inject provider promotion/protection/revoke failures before preparation,
before the durable hook, during abandonment and after a known durable result.
Verify no fallible provider call is made in the visible step; no idle writer
retains writable mappings; failed revoke cannot silently release exclusion;
and known durable changes are recovered rather than rolled back. Mapped and
shared supply the real protection and durable-outcome fixtures.

The generations-owned typed-lifetime feasibility test precedes conformance:
exercise `ObjectLayout<T>` with noncopyable stored-pointer fields, fresh
construction, remapping and fresh-process reopen, including read-only mappings
and unchanged persisted bytes. Record the selected C++ lifetime rule and
compile on each supported toolchain; a passing runtime test alone is not a
proof that casting mapped bytes is valid.

Use a fast syntax-aware source scan over every source/header, including all
inactive platform files in supplied test worlds, to enforce compound
control-flow bodies and absence of preprocessor conditionals in user C++.
Compilation is supplementary, not the only way disabled branches are checked.
No runtime, platform or syntax tests have been run for this documentation task.

Shared [snapshot rationale](../../dev-docs/DESIGN_RATIONALE.md#separate-model-behavior-from-storage)
and [deterministic replay rationale](../../dev-docs/DESIGN_RATIONALE.md#deterministic-working-copies)
explain the cross-component guarantees used above.

## Implementation sequence and completion

1. Agree the sealing clarification and the mapped lazy-attachment boundary;
   record the accepted semantics in the shared contract ledger before coding
   a public protocol that depends on either. Freeze typed space identity,
   segment namespace and descriptor/root configuration with mapped and engine.
2. Build typed coordinates, codec and pointer policies against a tiny fake
   space; establish golden bytes and checked failure reasons. Prove the
   binding's typed-lifetime mechanism with store's `ObjectLayout<T>` protocol
   and mapped reopen fixtures before admitting persisted typed access.
3. Implement whole heap spaces and address registration, then deterministic
   allocation/rewind with exhaustive small-size rollover and failure tests.
4. Add descriptors, roots, bootstrap and snapshot traversal; then writer
   exclusion, commit states and the no-fail release-store publication step.
5. Bind store fixed references and access leases; run AllocationStore
   conformance and object-table's downstream integration world without adding
   an object-table production dependency here.
6. Export world-parameterized tests and have mapped instantiate them. Exercise
   real cross-process publication, first-segment attachment and seal/abort
   behavior at that boundary.
7. Run engine live-apply/replay byte comparison on heap and mapped bindings.
   Verify poison/reopen handling with shared's definite/unknown journal
   outcomes and opaque prepared journal mark.

Complete means the exported suite passes on heap and mapped; no source
dependency reaches the OS or model; required hot reads allocate nothing;
canonical replay bytes agree; and the shared owners have resolved the explicit
contract conflicts. A standalone author can implement the isolated pointer,
heap, allocation and snapshot portions while coordination continues, but must
not mark the full component compliant before those integration gates close.

## Required coordination

| Item | Owner and consumers | Status / closing evidence |
| --- | --- | --- |
| Immediate rollover sealing versus writable transaction reuse | Generations with store, object-table, mapped and shared | Confirmed requirements conflict, illustrated above. Proposed publish-boundary closure needs acceptance; passing copy/rollover/update/abort and crash tests closes it. |
| Hot allocation-free following versus lazy mapping | Mapped with generations/shared | Interface interpretation to agree. Prepare cold mappings before store reads; test first read in another process without hiding allocation in warmed resolve. |
| Per-tier segment-number namespace | Generations with mapped/shared | Proposed; confirm two independent writers produce the same numbered layouts under interleaved replay. |
| Frozen roots and journal mark | Engine/shared/journal with generations | Prepared commit ticket must supply the final stored mark before the hook. Test definite failure, unknown outcome and publication crash points. |
| Writer protection and no-fail publication | Generations writer policy with mapped/files and shared | All fallible writable-view revoke/protection/freeze preparation precedes durable hook. Visible step has no fallible provider work. Failure after known durability poisons/requires recovery; failed revoke cannot release still-usable writer access. |
| Lower-tier link and overlay views | Generations with engine/core/shared | Proposed identity-plus-generation link; engine captures live overlays per operation. Test fixed multilayer view stability while parents commit. |
| Checked access and store-object lifetime | Generations owns its binding; store owns `ObjectLayout<T>`/lease protocol; base supplies admissibility/schema/encoding; mapped supplies reopen fixtures | Prove/test typed lifetime for fresh allocation, noncopyable fields and read-only mapped reopen; reject escaping mutable aliases. No base construction-helper dependency exists. |

No optional reclamation, private object cache, earlier-target-only policy,
cross-tier structure sharing or background checksum feature is introduced.
Their absence does not block this repository's requested first build.
