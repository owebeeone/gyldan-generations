# gyldan-generations design

Status: 17 November 2026. The heap-backed downstream development milestone is
implemented; [API.md](API.md) selects delivered spellings and limits. Sealing
and mapped integration remain later phases, not completed acceptance. The
broader design below retains proposed interfaces and full-system gates.
[Requirements](REQUIREMENTS.md) remain
authoritative. Implementation context is those requirements, this design,
the applicable [coding rules](../../dev-docs/CPP_CODING_STANDARDS.md), and the
generations-related rows of [dependency contracts](../../dev-docs/DEPENDENCY_CONTRACTS.md).
Publication-boundary sealing is settled; remaining provider protocols appear
in [required coordination](#required-coordination).
The [phased implementation plan](IMPLEMENTATION_PLAN.md) schedules heap-backed
development before mapped integration and sealing as the last functional phase,
with used-end bookkeeping and publication boundaries established earlier.

## Responsibility and scope

This repository supplies the allocation-only store on which Gyldan runs:
position-independent segment pointers, aligned deterministic allocation,
immutable generation descriptors, snapshot acquisition, writer lifecycle and
heap segments. All components are header templates. It defines the contracts
implemented by the file-backed segment space; it contains no file, mapping,
operating-system or model operation. It also supplies the nonwaiting
process-memory writer lock required by GEN-83.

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
separate coordination. The current delivered heap milestone and its explicit
remaining integration gates are recorded in API.md and VALIDATION.md.

## Contracts and semantic types

The following names are proposed. The required semantics, ownership and failure
boundaries are the part consumers can rely on during design.

| Contract | Meaning and owner |
| --- | --- |
| `SegmentSpace` | Fixed indexed segment views for one independently committed tier. `view(number)` gives body bounds, tier, mapping base and sealing state after this provider's required mapping and first-use admission; either can propagate a provider exception. |
| `WritableSpace` | Creates whole segments at the tier's fixed configured capacity and receives `seal_segment(number, sealed_by_generation, used_end)` after publication for checksum extent. First-build storage never grows or shrinks. |
| `DatabaseSpace` | Adds an externally located publication word and stable space identity. |
| `AddressTable` | Resolves an address to an immutable segment registration in bounded time; supplied separately by heap or mapped space. |
| `WriterExclusion` | Acquires exclusive writer ownership without waiting, fails by a named reason, releases through RAII. The caller supplies the actual primitive. |
| Writer-phase provider policy | Grants transaction-writable views under writer ownership, performs fallible protection/revoke preparation before durability, and invalidates views before writer ownership is released. Heap supplies logical checks; mapped supplies OS protection through files. Exact policy spelling is proposed. |
| `AllocationStore` binding | `transaction` is an open commit; `published` is a snapshot; fixed references wrap segment pointers and enforce store access through the supplied transaction. |
| Lower-tier state data | Plain tier identity and local generation numbers only; the engine/assembly selects and takes each lower generation itself. Generations does not follow a cross-tier pointer or choose overlay visibility. |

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
All null runtime pointers compare equal and sort before non-null pointers.
Hashing uses the same semantic space/segment/offset identity, never an address.
Implicit target-type conversions are allowed exactly where the corresponding
C++ pointer conversion is allowed; checking policies can convert and compare
across forms. Named type changes remain separate from implicit conversions.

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
| Lower-tier data support, if selected | Optional plain-data codec; representation/place remain an explicit open decision, and selection belongs to the caller. |
| `heap_segments.h` | Whole heap segments, direct index, address registration and sealing stand-in. |
| `heap_lock.h` | Copyable lock name and nonwaiting process-local RAII exclusion. |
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
the encoded 64-bit word, with acquire loads and release stores by default.
Each operation uses one atomic instruction. Assert lock-free 64-bit atomic support and the
required alignment at compile time. Compare-exchange translates its expected
value back to a runtime pointer on failure. Null assignment still checks that
the containing object is writable when made through the store interface.
Generations owns the lifetime-start and typed-access mechanism for its
allocation/mapping binding. Base supplies admissibility and encoding; it
supplies no construction or mapping-lifetime helper. Store's proposed
`ObjectLayout<T>` is one possible initialization/field protocol, not a mandatory
new schema every admissible object must declare. Exercise supported/default
binding routes before requiring extra per-type machinery. Do not infer from `StoreObject`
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
atomic word load. Once the target is available, successful following allocates
nothing and builds no diagnostic text. Available means mapped through this
pointer's own segment-space provider and admitted after its existing required
first-use integrity checks. A physical mapping alone, or another open's ready
mapping, does not establish this provider's availability. GEN-22/23/29 permit
the necessary additional work of attachment and first-use admission: the same
ordinary access path asks for its indexed target view, and the provider maps
the segment if needed and completes its existing trust checks before returning
a usable body view. It may allocate the required resources and raise its
exception on failure in either checking mode.
This is not an exception for arbitrary first-read caching or size-dependent
searches. Clients need no explicit prewarm step or whole-database mapping.
The mapped assembly maps all existing segments in the selected handle's
working set when that handle opens; this does not add a whole-handle checksum
scan. Existing MAP-41 first-use body verification can therefore remain pending
on a physically mapped segment until first access. Demand attachment remains
necessary when another process subsequently publishes newly created segments to an already
open session; it does not require opening unrelated handles or changing how
the assembly selects ancestor state.

The proposed existing `SegmentSpace` entry point remains
`SegmentView view(SegmentNumber) const`, without a `noexcept` requirement.
Its logically const implementation records the mapping and admission state in
this open's private registry and exposes no usable body view before admission
succeeds. Heap returns its already available view. Mapped performs its file
operations and existing integrity validation itself; generations
neither imports a file error type nor performs file I/O. A provider exception
passes through the following calls unchanged, rather than through an internal
retry protocol or signal handler:

| Access entry point | Attachment/admission route and failure boundary |
| --- | --- |
| `SegmentPtr::get()`, `operator->`, `operator*` | Resolve this pointer's target through `space.view(segment)` before exposing its address; checked and unchecked forms propagate attachment or required first-use validation failure. |
| `StoredSegmentPtr::load(order)`, `operator->`, `operator*` | Atomically decode the word, find the holder's space from its address, then use that space's admitted target view; provider failure propagates. `locate(order)` also propagates if its chosen validation resolves the target; extracting coordinates alone requires no mapping. |
| `resolve(space, segment, offset)` | Uses the same potentially fallible view lookup, not a separate unconditional-noexcept shortcut. |
| `GenerationStore::fixed_ref::readonly(tx)` and `stored_fixed_ref::readonly(tx)` | Follow their runtime/stored segment pointer through the same route before returning the pointer or chosen read lease. Both policies preserve the provider error; transaction validation remains checked-only where GEN-17 specifies. |
| Snapshot acquisition or reference access that resolves further metadata | Each required target resolution follows the same rule; wrapping a pointer in a descriptor reader, lease or reference must not suppress its provider attachment/admission exception. |

These potentially attaching/admitting accessors and their forwarding wrappers
cannot be unconditionally `noexcept`, including unchecked specializations. Pure null,
identity, coordinate and ordering operations remain nonthrowing when they do
not access a target. The higher storage boundary preserves the provider's I/O
failure and the Python binding translates it into a Python exception; this
adds no Python or files dependency here.

An indexed segment reported absent remains the existing checked
`unknown_segment` case. A known segment whose backing cannot be opened or
mapped raises the provider's I/O exception, never a fabricated unknown view.
An existing provider integrity check that finds checksum damage propagates
its named damage reason, distinct from genuine I/O failure. Damaged
pointer/descriptor bytes retain their existing validation reasons.
Unchecked following still omits optional pointer validation; permitting an
attachment exception does not make invalid unchecked pointers valid inputs.

Checked validation follows a fixed sequence: null semantics, known segment,
representable nonzero offset, body bounds including full object extent,
alignment, same-space/same-tier rule, optional pointer-specific rule, then
snapshot mark or live commit ownership. Subtraction-based extent checks avoid
integer wrap-around. Errors carry `PointerFault` values; the enum must include
separate reasons for sealed target and invalid transaction/lifetime where the
store error family does not already own them. Text is built only on failure.

Checked stored-word write, exchange and compare-exchange validate both the
holder's registration and the target's registration/space before modifying
the atomic word; rejected operations leave it unchanged, including failed
validation during compare-exchange. An unregistered holder also refuses load.
A runtime pointer made from an unregistered address refuses in both checking
forms. Construction from coordinates refuses offset zero and offset at or
above 2^48 with separate reasons. Null-to-address yields null in both forms;
checked dereference reports a distinct null reason. Runtime pointers resolve
their segment base anew on every follow so they survive removal and later
reattachment at another address; checked follow refuses during the absence.

The build selects a default checking policy by its selected configuration
header, gyldan-store's `gyldan/store/default_check.h`, and both policies
coexist in one program. Unchecked low-level pointer
operations have no validation exceptions beyond the two runtime-pointer
construction paths specified by GEN-19/25; required provider attachment/admission
can additionally fail through any access path that invokes it. Store allocation errors and snapshot validation retain
their separate mandatory errors in both policies. A checked-only pointer rule
may reject types at compile time and receives source/target segments plus
target extent after built-in validation; its error reaches the caller
unchanged, and unchecked following calls no such rule.

Because low-level pointers have no snapshot argument, their `load()` validates
physical bounds and tier legality only. The generation-bound refusal in GEN-20
is enforced by the transaction-aware fixed reference and snapshot resolver.
Allowing low-level access to bypass this wrapper is not a valid structure API.

## Allocation and unpublished state

The configured segment size, first-object offset, allocation metadata layout
and alignment policy form a format/layout configuration. Live
apply and replay use exactly the same fixed configuration for a tier. GEN-37
declares one uniform payload maximum that fits an empty configured segment
after headers, allocation metadata and every supported alignment. The local
policy computes it as configured capacity minus the first possible payload
offset rounded up to 4096-byte alignment, using the largest fixed allocation
metadata prefix for that configuration. Every allowed smaller alignment then
fits the same advertised maximum; do not introduce a hidden alignment-specific
limit. This conservative maximum need not consume every physically fitting
byte under weaker alignment and imposes no arbitrary numeric/fractional cap.

Check size against this advertised maximum before moving the mark, creating
a segment or changing roots/extents. Exceeding it raises store's `too_large`
in both policies. If an allowed request merely exceeds the current segment's
remaining space, roll into the next same-capacity segment. Automatic larger
segments and physical tail truncation are deferred; they are not provider
handshakes needed to finish this first build.

`SegmentSize` exposes the size unit, minimum, maximum (2^48 bytes), default and
size-validity predicate. The unit is one generations-owned multiple of 64 KiB;
its exact value/default are local format choices to settle with mapped. Every
provider accepts the same set of integral-unit sizes, with no additional
provider size rule for choosing a unit's configuration. The representation
maximum is not the currently configured object maximum. A whole-segment create refuses a taken number and invalid
size using shared `SegmentRefused` reasons, leaves existing state unchanged
and never occupies a previously free number on failure. A writer rejects an
invalid configured size or a different size for an already configured tier
at construction with the existing invalid-segment-size reason. Generic heap
space tests may exercise each allowed capacity independently; a production
writer never mixes capacities within one tier.

For an allocation, compute the checked aligned position at or beyond the
current mark, reserving any fixed-reference metadata prefix, then its end.
If it fits, zero the prefix, payload and deterministic alignment gap before
initialization. If it does not fit, close the current allocation frontier and
start at the next segment's first-object position. Never choose a segment by
an address, free-list traversal, hash order, wall clock or thread timing.
Every allocation address and offset satisfy both the requested alignment and
eight-byte minimum; every provider supports requested alignment through 4096.
Zero size, size above the advertised configured maximum, alignment over 4096 and
new-segment exhaustion use store's respective `AllocationRefused` reasons in
both policies. Reserve/create/register successfully before advancing the mark;
a refused allocation leaves the next placement unchanged. Numeric overflow
cannot wrap into a valid request or pointer.

The writer keeps a per-segment used-end ledger alongside its allocation mark.
Each end is an exclusive byte offset from the segment's beginning, including
the full retained allocation prefix: metadata, required alignment padding,
payloads and generation descriptors. Initialize the published frontier
segment's entry from its base mark and include any retained bootstrap body
extent; headers are always retained separately. Advance an entry only when an
allocation succeeds. A request that cannot fit leaves the earlier segment's
end at the last successful allocation, not at its capacity. Existing bytes
from abandoned attempts do not contribute merely because they remain mapped.

Rewind restores the retained used end in its target segment and discards
ledger entries above it along with those allocations. Abandonment restores
the base's extents and mark, leaving the physical segments available for reuse.
Freeze the resulting entries after descriptor allocation and before
publication. For each newly sealed segment pass its exact entry and the
published generation number to the provider. Retain these frozen values for
notification retry; never substitute a later generation or a maximum address
ever written. This ledger is runtime allocator bookkeeping, not a new required
descriptor table. Deterministic recovery replay can rebuild lost entries from
the same allocation sequence and original capacity.

Initialize only the actual allocation range, its metadata and required
alignment padding. A retained segment is not cleared on abort or rewind, and
unused body pages are not touched to prepare future allocations. Reused bytes
are zeroed as they are allocated again. File-backed providers can therefore
retain and map whole segments without this allocator forcing their unused
pages into RAM. Provider headers and explicit integrity work have their own
required access ranges. Instrument initialized ranges, including reuse after
rollback, rather than asserting an OS-specific exact resident page count.

Ordinary allocation and rollback follow this sequence (GEN-30/34/95):

1. Allocate in the contiguous space above the current allocation mark when
   the aligned allocation fits.
2. When it does not fit, move to the next segment. Reuse its existing file;
   create a segment only when the space does not already have that number.
3. On abort, restore the published allocation mark. Existing segment files
   remain available and writable; their existence is independent of whether
   the transaction that first used them committed.
4. Later transactions begin from that mark and may keep allocating in the
   earlier segment across several successful commits.
5. When a later allocation finally needs the next segment, reuse the retained
   segment. Zero the newly allocated ranges under GEN-31/34. Abort alone is
   no reason to remove, recreate or seal that file.

The reuse fixture rolls into a second segment, aborts, commits several smaller
transactions in the first segment, and then advances into the retained second
segment. Assert unchanged file identity and creation count, correct allocation
marks, zero-filled reused ranges and unchanged published data throughout.

The retained-file rule completes first-build rollback and reuse: the same
fixed per-tier capacity and layout apply to the aborted attempt and every
later commit. A different existing capacity is a configuration mismatch to
refuse, not an invitation to replace or resize that segment. Future varying-
capacity allocation and physical trimming remain in
[deferred storage features](../../dev-docs/DEFERRED_STORAGE_FEATURES.md).

The checked store binding keeps immutable allocation metadata sufficient for
object extent, type, creating generation and ownership validation. Its exact
prefix encoding is private to this binding and versioned with the layout.
This metadata is a design choice for checking, not permission to impose checks
on the unchecked fixed-reference path: GEN-17 ignores its transaction there.
Each binding's configuration fixes its layout for apply/replay; byte equality
is required for the same calls and configuration, without inventing a new
requirement that distinct checking configurations have identical metadata.

The open commit has its base snapshot, next generation number, current mark,
candidate roots, live epoch and a sequence of allocations/frontier crossings
with their per-segment retained used ends.
It can write only its own allocation ranges. Its published base prefix is
read-only even if physically in the same currently writable segment. The
allocation ledger is writer-private; persisted checks never rely on another
process's addresses or private containers.

`AllocationMark` can be constructed from typed segment/offset coordinates;
headers and unrepresentable offsets have named refusals (GEN-112).
`rewind(mark)` refuses positions below the commit's starting mark or above its
current mark without changing state (GEN-39). It discards allocations and
provisional crossings above an accepted mark and invalidates their leases;
reused ranges are zeroed, including after cross-segment rewind. It does not
invent a root savepoint in the coordinate-only mark. Callers must replace any
candidate root referring into a discarded range before publication, whose
root validation rejects such references. Published roots remain unchanged.

Initialization is a staged operation: allocation failure or initializer
failure yields no published reference. The failed allocation can be rewound
only while no later allocation/root refers to it. Higher structures should
prepare all potentially failing allocations/checks before no-throw field
installation, as defined by gyldan-store; this repository does not add generic
nested transactions to that interface.

## Generation descriptors and publication

A descriptor is stored in the same tier as its state. Its versioned layout
contains the generation number, previous descriptor pointer, final allocation
mark and exactly 16 root slots, all words big-endian. Any optional lower-tier
plain-data representation remains a separately identified proposal. Every
padding/reserved byte is zero. Its final allocation mark includes the
descriptor itself. Out-of-range root slots have a named refusal. Root slot
meaning belongs to the engine, never to this repository.

Bootstrap creates a zero-root first descriptor at a space-supplied place and
publishes it before returning a usable database space. It has the first
generation number, no previous descriptor and the starting allocation mark;
its special placement is readable from every generation without a commit
allocation. Later descriptors lie below their own final marks and name the
immediate prior generation. There is always one valid
published generation in a database space; the allocation-only empty heap
fixture is the explicit exception. Generation numbers advance exactly once per published
descriptor; failed or abandoned commits do not consume one. History follows
the immutable previous chain; lookup of an old generation may be linear in
generation distance, unlike ordinary current reads.

A commit begins with every base root and carries forward any slot not set.
Even a commit with no user allocation or changed root publishes the next
generation, allocating only its descriptor (GEN-46/48). Snapshots expose their
descriptor pointer for taking the same generation again and a `RootValues`
value whose equality compares all 16 runtime pointers (GEN-55).

A writer owns one tier's exclusion. `for_life` acquires it when the writer is
constructed; `on_demand` requires explicit hold/release. A refused acquire
changes no writer state. Releasing while a commit is live is refused. Begin
reads the latest publication only after ownership is held, checks there is no
other open commit, and seeds its roots from that generation.

A second construction path borrows an already held lock. It accepts a lock
type with no naming/constructing interface, counts as held for the writer's
life, and neither releases nor destroys that lock; its caller retains and
outlives it. Only the acquiring path requires construction from a lock name.
Begin without ownership, nested begin, repeated hold, hold/release on a
for-life writer and release with an open commit have distinct usage reasons.
The collaborator's contention error propagates unchanged. The process-memory
lock supplied here uses a copyable name holding shared process-local atomic
state; a nonwaiting atomic acquire refuses a second holder, and holder
destruction releases it without an operating-system call. Independent names
exclude independently (GEN-83).

The observable commit states are open, published and abandoned. After leaving
open, allocate/write/rewind/root-set/publish/abandon refuse with the named
commit-not-open error. Immediately before publication, compare the current
publication word with the commit's base descriptor; mismatch refuses without
publishing even when a faulty exclusion collaborator admitted another writer.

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
   here, before durability. No later allocation or mutation of the candidate
   generation is allowed within this publication attempt. Check that the publication still names the
   commit's base before calling the durable collaborator.
3. **Before-visible hook:** call the supplied collaborator while exclusion is
   still held. It makes the logical change durable or reports failure. It must
   not modify the frozen descriptor, move the frontier or publish anything.
   The AllocationStore binding also accepts a hook taking `const published &`:
   this is the prepared candidate, not the current visible publication. An owner
   may use its checkpoint to prepare a private immutable return view in another
   same-incarnation context before calling its durable collaborator. Mapping or
   return-view preparation failure leaves publication unchanged. The owner must
   discard the candidate on failure and expose it only after successful publish;
   candidate reads must not leave reusable-byte caches in future live readers.
4. **Visible:** finalize only the already-prepared logical freeze state, then
   one release store installs the descriptor pointer in the separate publication
   word. This step is non-throwing and allocates nothing. It performs no provider
   protection change, I/O, mapping operation or other fallible provider work.
5. **Finish:** invalidate mutable leases, retire the commit, and notify the
   provider of each newly sealed segment, this published generation number and
   its frozen exact used end.
   The notification follows the release store (GEN-94); durable seal completion
   can be asynchronous. No fallible bookkeeping may retroactively turn
   a successful publication into an ordinary failed commit. The provider can
   identify completed segments from published frontiers after a process exit,
   but their exact used ends require retained notification facts or existing
   deterministic recovery replay. A frontier alone is insufficient. Leave seal
   completion pending until the original extent and generation are known;
   the in-process queue is not a durability authority.

Journal cursors required by ENG-33 must be known before descriptor freeze.
The engine/shared journal adapter therefore reserves a deterministic append
result or prepares a commit ticket before this hook, then uses the hook only
to complete its durable write. An API that first invents the stored journal
mark after the descriptor has frozen is incompatible and must be reconciled
by the provider owners. Generation code never interprets a journal cursor.

Any failed publication before visibility leaves the publication word unchanged
and the commit open, as GEN-63 requires. Restore a retryable local preparation
state without a second descriptor allocation; the caller can retry publication
or abandon, and a generic failing-hook test must later publish the same commit.
The fallible provider-preparation protocol must preserve this behavior; its
retry/revoke details are an integration proof, not permission to consume the
commit on failure.

The shared assembly separately classifies definite versus unknown durable
outcomes. Its I/O failure policy can permanently stale the public session,
retain the engine's logical base-plus-pending view and forbid another public
write attempt; this does not alter generations' generic open-state contract.
Only a proven not-committed outcome permits ordinary abandon/reuse. On unknown
outcome the assembly preserves enough state for recovery and does not retry or
roll back as though non-commit were known. Generations discovers no durable
truth and adds no generic retained logical snapshot facility.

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

Taking a snapshot, from the publication word or a directly supplied descriptor,
always validates GEN-54, including in unchecked bindings. Report base `Damaged`
with `missing` for null publication, `invalid_value` for an absent target
segment and `unknown_kind` for bytes that are not a valid written descriptor.
Zero-filled bytes are not a descriptor. Validate first-generation identity
against its null-previous rule in both directions. These boundary checks are
distinct from optional per-pointer checks; no malformed publication becomes
unchecked typed access. Failure while admitting a known descriptor segment
remains the provider's I/O or named integrity exception, distinct from a
successfully established absent or malformed descriptor.

## Publication-boundary sealing and reuse

GEN-90 through GEN-96 determine the protocol. The writable range begins in
the segment holding the published mark and includes every segment the open
commit has rolled into. Published prefixes are immutable, but owned objects
above that mark remain mutable after rollover. Rewind and abandonment seal
nothing and leave these ranges reusable by the next allocation sequence.

Publication makes every segment wholly below its final mark's segment
logically sealed: its body is never writable again. The segment holding the new mark
stays open. Only after the release store, call the space's sealing operation
for every newly completed segment with the same published generation number
and that segment's frozen used end.
A failed publication emits no seal notification. Heap records the sealed
state and generation number; mapped owns durable contents, seal metadata and
physical protection. An asynchronous durability failure cannot unseal a
logically sealed segment or revoke the published generation. Shared owns
recovery/reporting of that failure.

The proposed handshake is
`seal_segment(SegmentNumber, GenerationNumber, base::ByteOffset used_end)`.
The offset is relative to the segment/file beginning and excludes its endpoint;
the provider derives seal body contents as `used_end - first_object`. Keep all
headers and every committed allocation below that endpoint, including data
retained solely by historical generations. This is not a reachability scan,
compaction or reclamation. Completed segments may contain unused capacity
above their last allocation; logical closure does not make that tail data.

GEN-92's immutable body remains distinct from the kind-owned header seal
record. Mapped may complete that record asynchronously through its existing
file handle while the segment mapping remains read-only. Its sequence is:
make the immutable body durable through the mapping; write the seal record
with its content CRC-32C and record CRC-32C through the file handle; sync that
record; then apply filesystem read-only protection as an extra safeguard.
Every record keeps the exact generation supplied by the successful publication.
Generations issues the logical seal notification and performs none of these
file or protection operations; it acquires no filesystem dependency.

First-build segments retain their full configured physical capacity after
sealing. No trim worker, all-mappings-gone protocol, shorter-EOF admission or
regrowth mechanism is required. Automatic larger segments and unused-tail
truncation are explicitly deferred in the
[future storage record](../../dev-docs/DEFERRED_STORAGE_FEATURES.md).

Exact used extents remain necessary for seal checksums, independently of that
deferral. The provider view exposes `capacity()` and the safe body interval
`[first_object(), end())`; its physical length must equal capacity. Once a
frozen seal extent is available, `end()` is that exact used end. Another open
can observe logical closure before the extent arrives; after validating full
physical size it may retain the original-capacity bound under the existing
snapshot/allocation checks, with writes still forbidden. No shared
prepublication extent table, reader wait or last-write guess is introduced.
Pointer checks use the admitted body bound and snapshot limit, preserving
indexed hot resolution. Heap and file-backed spaces retain equal physical
capacity and logical layout; a shortened file is damage, even with an otherwise
valid seal. One capacity describes first-build physical storage.

Filesystem permission state proves neither a valid seal nor durable contents
and supplies no cache-validity shortcut. Recovery still uses the validated
seal and content checks under mapped's contract. Failure to apply the final
protection is reported by the owning provider/assembly without undoing an
already durable seal, permitting body writes or changing the committed outcome.

Seal generation numbers are recovery coordinates (GEN-96). Every committed
allocation and descriptor of an earlier generation lies below that sealed
boundary; the sealing generation's descriptor lies above it. Replay resumes
at the generation named by the newest durable seal, not after that generation:
part of its own commit can occupy the sealed prefix, and deterministic replay
reproduces the same placement. Mapped/shared own how trusted sealed contents
are compared or retained during rebuilding, without writing those immutable
contents through an ordinary commit. Recovery covers history since that seal
(SHR-47); a multi-segment commit or delayed sealer can leave several segments
to reconstruct. No one-segment bound, transaction-size cap or hidden wait is
added.

## Independent tiers

All ordinary stored pointers remain within their source tier. The check is
performed before assigning/exchanging a pointer, including from a runtime
pointer associated with another open. A structure never spans tiers. The
optional pointer-specific rule can further restrict targets; no default
earlier-address-only rule is imposed because objects in one open transaction
may legitimately refer to allocations made later in that transaction.

GEN-73 permits only plain tier identity and local transaction numbers to cross
tiers. Such data may describe several lower tiers, but carries no stored
pointer for generations to follow. Its representation and place, whether a
dedicated descriptor field or caller-owned root data, remain Open Decision 1.
The engine/assembly uses that data to select and take each lower tier's own
generation at the start of a read. It checks its model ancestry and pins the
resulting view; generations checks each selected snapshot independently.

The higher tier neither changes nor keeps a lower tier alive. Available-space
lifetime belongs to the assembly and reclamation is out of scope. A live
overlay can capture newer parent state per operation, while a fixed handle
pins the entire captured view; none of this rewrites an immutable child
descriptor. These are engine semantics rather than a generations-provided
link resolver. The optional earlier-target-only pointer rule remains an open
local policy choice; no catalogue file-dependency graph justifies imposing it.

## Heap space and exported test worlds

Heap segments allocate their full requested valid size and at least 4096-byte
base alignment once. Each writer uses its tier's fixed configured capacity;
generic space fixtures can choose another allowed capacity for another world.
No segment moves or resizes. Creation installs a stable segment record in a
direct number index and in the heap address table before pointers become
visible. A failed creation leaves neither a discoverable partial segment nor
an advanced allocation mark. Segment and registration destruction happens
only after the open lifetime has ended.

An allocation-only heap fixture can start with no segments and no publication
(GEN-85); database construction instead bootstraps immediately. Heap exposes
each recorded seal generation and rejects sealed writes in checked access.
The copyable-name heap lock is tested both across copies of one name and
between independent names.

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
| GEN-10, GEN-11, GEN-12, GEN-15, GEN-16 | Golden 16:48 words, zero-null/null-first ordering, runtime/stored round trips, deleted copy operations, remapped bases and distinct spaces with equal coordinates. Check forbidden zero/header targets. |
| GEN-13, GEN-18 | Heap and mapped register source ranges; test first/last slice boundaries and two opens with equal segment numbers; instrument bounded lookup counts. |
| GEN-14 | Compile-time size/alignment/lock-free assertions; stress concurrent encoded loads/stores/exchange/CAS and verify whole coordinates with correct expected updates. Real interprocess variant is run by mapped. |
| GEN-17, GEN-20, GEN-21 | Provoke unknown segment, header, extent overflow, alignment, beyond-generation, tier and published-write errors; assert named reason rather than message. Low-level and transaction-aware checks are tested separately. |
| GEN-19, GEN-24, GEN-25, GEN-26, GEN-27 | Construct zero/2^48 offsets and foreign addresses; reject unregistered holder/target, other space and invalid targets on store/exchange/CAS without changing the word; distinguish null address from null dereference. Exercise mandatory constructor refusals in both policies. |
| GEN-28, GEN-29 | Retain runtime pointer through test-space detach/reattach at a new address; genuinely absent checked follow refuses. Build with each default policy and both forms side by side; cold provider errors propagate through unchecked access without termination or enabling optional validation. |
| GEN-22, GEN-23 | Allocation/formatting instrumentation remains untouched on already admitted successful follow in this provider; inspect indexed hot resolution. Exercise unmapped targets and mapped-but-unverified targets through runtime get/dereference, stored load/dereference, resolve, fixed-reference reads and snapshot metadata access. First-use validation precedes body exposure; I/O and named integrity failures stay distinct. Verify no implicit prewarm requirement and allocation-free subsequent reads. |
| GEN-30, GEN-31, GEN-32, GEN-33 | Small segments force exact rollover, padding and eight-byte-minimum alignment; same calls under different base addresses yield identical canonical bytes and unchanged published prefix. |
| GEN-34, GEN-35, GEN-36 | Rewind restores mark and used-end ledger; whole fixed-capacity creation and retained allocated/history bytes survive. Cross-rollover abort/retry matches clean execution. Heap and mapped retain full lengths after sealing; truncation is deferred. |
| GEN-37, GEN-38, GEN-39 | Accept the declared payload maximum at every supported alignment; refuse one byte above it as too_large before any state/create change. Next valid placement matches a control run; rewind below base/above current changes nothing. Automatic larger-segment behavior is deferred. |
| GEN-40, GEN-41, GEN-42, GEN-43 | Golden descriptor layout including final mark, all root slots, prior pointer and initial generation; poison unknown padding; reject invalid roots before hook. |
| GEN-44, GEN-45 | Reader stress sees only complete before/after root sets; publication storage is outside segment ranges and remains writable after all old segments seal. |
| GEN-46, GEN-47, GEN-48 | Exact first-generation special placement/roots/prior pointer; roots carry forward, and a no-change commit allocates only its next descriptor, whose own mark bounds it. |
| GEN-50, GEN-51, GEN-52, GEN-53 | Hold old snapshots across many publications; assert no shared writes or lock acquisition by readers; walk history and refuse a later allocation through an old snapshot. |
| GEN-54, GEN-55 | Take snapshots in both policies from null/unknown/zero-filled/misidentified descriptor sources and assert named Damaged reasons; retake via descriptor pointer and compare all-root values. |
| GEN-60, GEN-61, GEN-62 | Both lock modes, refused second writer, explicit hold/release misuse, nested begin refusal, newest generation sampled only after acquire. Run per-tier independent writers in assembly integration. |
| GEN-63, GEN-64, GEN-65 | Failure at every pre-publication step leaves commit open and publication/roots unchanged; retry a failing hook successfully. Separate assembly unknown-outcome staleness from generic commit state; verify forbidden published writes and cross-rollover abort/retry byte equality. |
| GEN-66, GEN-67, GEN-68, GEN-69 | Every closed-commit and writer misuse has its named reason; move publication under a deliberately faulty lock and refuse publish; borrow a held unnameable lock without releasing it; reject invalid segment configuration. |
| GEN-70, GEN-71, GEN-72 | Two tiers commit independently; reject ordinary pointers both upward and downward, including null replacement of a published holder; structures remain tier-local. |
| GEN-73, GEN-74 | Higher tier stores only plain lower-tier coordinates; caller captures lower generation separately and lower bytes/lifetime remain unaffected. Rule rejects a type at compile time and a target after built-in checks, propagates its error, and is never called unchecked. |
| GEN-80, GEN-81, GEN-82 | Heap/mapped worlds share body bounds, bytes and pointer faults; checked heap sealed-write refusal; mapped reruns all exported tests and supplies page-protection tests. |
| GEN-83, GEN-84, GEN-85 | Copied heap-lock name refuses second holder, destruction releases, independent names do not conflict; address alignment through 4096; empty allocation-only space versus bootstrapped database factory. |
| GEN-90, GEN-91, GEN-92, GEN-93, GEN-94, GEN-95, GEN-96 | Mutate the same owned copy after rollover; publication supplies exact retained used ends and original generation after release. Metadata/padding/history remain; speculative tails do not enlarge the extent. Rewind/abandon preserve reuse; prior descriptors are sealed and this descriptor remains above. Retry/replay reproduces stamps/extents. Mapped/shared test seal/protection ordering, full sealed file lengths, slow sealing and multi-segment recovery; permissions are not durability evidence. |
| GEN-100, GEN-101, GEN-102, GEN-103 | View distinguishes configured capacity from known safe body end, with physical size always equal to capacity. Before exact seal extent arrives retain existing checks; afterward enforce it. Reject short files, invalid capacities and existing-unit configuration mismatch without resizing; preserve the supported SegmentSize domain. |
| GEN-110, GEN-111, GEN-112 | Ordered/unordered pointer keys agree across types/policies and nulls; implicit conversions respect C++ target conversion; construct valid marks and reject header/unrepresentable offsets. |

Additional checks cover integer exhaustion with narrow types, failure to
register a segment, no reference returned after initialization failure, and
roots pointing into rewound allocations. Replay fixtures compare complete
canonical headers and bodies under two different virtual layouts; excluded
provider-local root-file boot/process fields are explicitly outside that byte
comparison. Checks do not silently compare only user payloads.

Use a partial-tail rollover fixture to capture the exact segment boundary
before the next allocation. Add metadata/alignment gaps, descriptors and an
object retained only by an older published generation. Allocate farther,
rewind/abandon, then publish a smaller allocation sequence; compare each frozen
used end with a clean replay. Repeat seal notification with its original
generation and extent. Heap and mapped fixtures preserve full configured
lengths after seal completion. Every retained pointer still resolves, and
known body bounds refuse out-of-range checked reads. A shortened file is a
damage fixture, never a successful alternative seal state.
Pause between release publication and extent notification: another open sees
logical closure with its original full file, keeps ordinary snapshot checks
and refuses writes. Deliver the extent, then validate the exact checksum/body
bound without changing physical length.

Exercise the uniform payload maximum at each supported alignment and every
allocating entry point, including fixed-object copy. Oversized refusal leaves
mark, extents, roots and segment count unchanged; the next accepted allocation
matches a control run. Distinguish configured maximum from representation
maximum. Retained-file abort/reuse fixtures also instrument initialized ranges
to verify that unused pages are not eagerly cleared or touched.

A small demand-attachment world counts attachment calls and injects a distinct
provider exception, independently of pointer-validation faults. Run cold
success/failure through each access path in both checking policies; assert
that no address or read lease escapes a failed attachment and the word,
transaction roots and publication remain unchanged. Repeat after successful
admission under the hot allocation/formatting guards. Also start with a mapped
but unverified target: record its required first-use checksum validation,
inject a named integrity failure distinct from I/O, and expose no body until
validation succeeds. Another open's mapping must not skip this provider's
admission. Mapped repeats these
cases with real file-open/mapping failures for segments created after a
handle's initial mapping pass, and the Python owner tests the
translation at its boundary. This does not require a file dependency in the
generations conformance headers.

Inject provider promotion/protection/revoke failures before preparation,
before the durable hook, during abandonment and after a known durable result.
Verify no fallible provider call is made in the visible step; no idle writer
retains writable mappings; failed revoke cannot silently release exclusion;
and known durable changes are recovered rather than rolled back. Mapped and
shared supply the real protection and durable-outcome fixtures.

The generations-owned typed-lifetime feasibility test precedes conformance:
exercise the selected lawful binding route with noncopyable stored-pointer fields, fresh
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

1. Implement the settled fallible demand-attachment route through the existing
   view operation, including existing provider first-use admission; confirm
   heterogeneous address-table routing with its owners. Freeze the uniform
   payload maximum and one fixed configuration per tier. Record chosen
   protocols without weakening allocation determinism or already admitted
   pointer costs. Freeze space identity, segment namespace, common
   size unit/default and descriptor layout with mapped and engine; retain the
   required 16 root slots and publication-boundary sealing.
2. Build typed coordinates, codec and pointer policies against a tiny fake
   space; establish golden bytes and checked failure reasons. Prove the
   binding's typed-lifetime mechanism with supported store routes and mapped
   reopen fixtures before admitting persisted typed access; field-policy
   spelling is an implementation choice if additional machinery is needed.
3. Implement whole heap spaces, the process-local lock and address registration,
   then deterministic allocation/rewind with per-segment used-end ledgers,
   atomic oversized refusals, and exhaustive small-size rollover/reuse tests.
4. Add validated descriptors, roots, bootstrap and snapshot traversal; then
   acquired/borrowed writer exclusion, retryable publication attempts and the
   no-fail release store followed by exact-extent, generation-stamped seal notifications.
5. Bind store fixed references and access leases; run AllocationStore
   conformance and object-table's downstream integration world without adding
   an object-table production dependency here.
6. Export world-parameterized tests and have mapped instantiate them. Exercise
   real cross-process publication, first-segment attachment and seal/abort
   behavior at that boundary.
7. Run engine live-apply/replay byte comparison on heap and mapped bindings.
   Verify poison/reopen handling with shared's definite/unknown journal
   outcomes, the opaque prior durable journal mark and the current attempt's
   identity supplied by engine.

Complete means the exported suite passes on heap and mapped; no source
dependency reaches the OS or model; required hot reads allocate nothing;
canonical replay bytes agree; and the shared owners have closed the explicit
provider integration gates. A standalone author can implement the isolated pointer,
heap, allocation and snapshot portions while coordination continues, but must
not mark the full component compliant before those integration gates close.

## Required coordination

| Item | Owner and consumers | Status / closing evidence |
| --- | --- | --- |
| Publication-boundary sealing and retained extent | Generations with store, object-table, mapped and shared | Settled GEN-90 through GEN-96. Notify original generation plus exact checksum used end after release publication; retry/replay preserves both. First-build sealed files retain full capacity and all historical allocations. Physical truncation is deferred, not a sealing completion gate. |
| Demand attachment/admission and pointer errors | Mapped with generations/shared; Python owns exception translation | Settled GEN-22/23/29: required attachment and existing first-use validation may perform needed resource work and propagate provider I/O or named integrity errors in both policies. Already admitted following in this provider retains its costs. Test mapped-but-unverified and unmapped targets through every direct pointer/fixed-reference path; no unconditional noexcept, caller prewarm or new eager checksum scan. |
| Configured capacity and retained-file reuse | Generations with mapped | First-build GEN-35/37 use one fixed per-tier capacity and uniform advertised payload maximum. Oversized requests refuse before state changes; abort retains same-capacity files for later reuse. Configuration mismatch refuses. Automatic larger segments and physical truncation are deferred in the linked storage record and do not block completion. |
| Per-tier segment-number namespace | Generations with mapped/shared | Proposed; confirm two independent writers produce the same numbered layouts under interleaved replay. |
| Heap and mapped source-address routing in one process | Generations with mapped | Requirements Open Decision 4: choose a shared externally supplied registry or pointer/table policy parameter after a small coexistence fixture. Preserve GEN-1 and bounded following; no OS reservation dependency is added here. |
| Frozen roots and journal coordinates | Engine/shared/journal with generations | ENG-33/36 store the prior durable mark plus the attempt identity before the durable hook, never a predicted future endpoint. Test definite failure, unknown outcome and publication crash points. |
| Writer protection and no-fail publication | Generations writer policy with mapped/files and shared | Fallible protection preparation precedes the durable hook while a failed publication remains open/retryable under GEN-63. Test retry and abandonment after preparation failure. Visible step has no fallible provider work; assembly I/O staleness/recovery remains separate, and failed revoke cannot release usable writer access. |
| Lower-tier data and overlay views | Generations with engine/core/shared | Requirements Open Decision 1: place/encoding of plain tier and generation data remains proposed. No stored pointer crosses tiers. Engine selects and takes lower snapshots per operation; test full fixed-view stability while parents commit. |
| Checked access and store-object lifetime | Generations owns its binding; store owns proposed access/initialization protocols; base supplies admissibility/encoding; mapped supplies reopen fixtures | Prove/test supported lifetime routes for fresh allocation, noncopyable fields and read-only mapped reopen; extra per-type field policies require demonstrated need. Reject escaping mutable aliases while preserving read-only borrowed lifetimes. No base construction-helper dependency exists. |

No optional reclamation, private object cache, earlier-target-only policy,
cross-tier structure sharing or background checksum feature is introduced.
Their absence does not block this repository's requested first build.
