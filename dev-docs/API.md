# Heap-backed generations development API

17 November 2026. Delivered development binding, not a frozen persistent
format or full requirements acceptance. Requirements govern behavior; this
document selects the implemented spellings where their examples were proposed.
Mapped integration and sealing follow the [phased plan](IMPLEMENTATION_PLAN.md).

## Package and store facade

Include `gyldan/generations/generations.h` or the relevant individual header.
The C++23 CMake target `gyldan::generations` uses only base/store in production.
Source and installed-package consumers are supported; CMake 3.25 is required.

`GenerationStore<Space, Lock, Check>` supplies the current AllocationStore
facade: transaction, published, fixed_ref, stored_fixed_ref and the normal
semantic quantity types. Defaults select HeapSegments, HeapLock and
`store::default_check`, which is checked access. `UncheckedHeapStore` selects unchecked explicitly. Both forms coexist;
this package supplies no copied-reference family, which object-table adds.

- Construct with a SegmentSize, a copyable space handle and lock name, or a
  space handle and caller-held lock. A held lock remains the caller's. Low-level
  Writer also accepts an unnameable held lock.
- `begin`, `latest`, `publish(transaction&&)` and `abandon(transaction&&)`
  implement store's BasicWorld lifecycle. The initial generation is one;
  the first open transaction builds two. `number()` uses TransactionNumber.
- The transaction exposes mark, rewind, used_ends, base, typed root and
  `set_root(slot, fixed_ref)`. `store.root(view, slot)` returns an erased fixed
  reference. Slot meanings belong to callers.
- `publish(transaction&&, hook)` prepares the candidate descriptor before the
  hook. Failure leaves publication unchanged and the commit open. Retry reuses
  the same descriptor. Once prepared, mutation is frozen; retry publication or
  abandon. The hook must not modify or independently publish the commit.

Fixed references implement create, copy, read, write, named as<U>, null,
equality and byte allocate/read/write. Typed read returns const T*, null for
null. Writes return store WriteLease. Mutable aliases must not escape callbacks.
Rewind conservatively expires all earlier leases in that open transaction;
obtain fresh leases for still-owned allocations. Completion expires leases.

Stored references are noncopyable eight-byte fields with transaction-aware
load/store/clear/read/write and central FieldValue/HeldValue/prepared writes.
Operation-time constraints permit self-referential types. Use ObjectLayout or
MemberLayout when cloning records with noncopyable stored reference fields.

Checked operations validate space, allocation type/size/alignment, reader mark
and writable-holder ownership, using named store refusals. Unchecked fixed
typed reads follow the pointer without inspecting their transaction. Provider
failures still propagate. Unsupported allocations use AllocationRefused.
Store facades must outlive their views/leases. Low-level Snapshot separately
pins the space context and retains heap mappings after the original space
facade is destroyed.

## Coordinates, pointers and layout

SegmentSize exposes unit (64 KiB), smallest, largest (2^48 bytes), standard
(4 MiB), allows(ByteCount) and validated of(ByteCount). Each space has one
configuration. HeapSegments alone is empty; database(size) also creates and
publishes the initial descriptor. Only headers and allocated ranges are
initialized, not unused body pages.

SegmentPtr<T, Space, Check> is a runtime space/coordinate value, with at,
from_address, as, get, dereference, equality/order/hash and compatible implicit
target/policy conversions. Identity uses semantic space identity and coordinates,
never address order. All nulls compare equal and first. Runtime pointers borrow
a live context and cannot be persisted.

StoredSegmentPtr<T, Space, Rule, Check> is one atomic big-endian word: segment
in the upper sixteen bits, offset in the lower forty-eight, zero for null.
Default construction writes nothing; fresh storage follows the supported
zero-filled construction route. It offers locate (runtime pointer), load
(address), store, exchange and compare_exchange. Updates preflight before the
atomic operation; lock-free support is asserted. Rule hooks are operation-time
require_type<T> and checked target validation after built-in checks.

This binding selects one space context per independently written tier. Checked
cross-domain pointers are refused; contexts have independent generation series,
publication and lock names. No structure or ordinary pointer spans tiers.

The private 64-byte allocation prefix contains canonical kind, exact size,
alignment, optional store type, creating generation, validity and reserved zero
words. Payload alignment is at least eight bytes and supports requests through
4096. The uniform maximum is currently configured capacity minus 8192 bytes,
which fits all supported alignments. Oversize refuses before changing the mark
or creating a segment. There is no automatic larger-segment allocation.

The 168-byte descriptor contains kind, generation, previous coordinate, mark
segment/offset and sixteen roots, all big-endian. It contains no object-ID
counter, file identity or boot identity. Bootstrap is in segment zero; ordinary
allocation starts in segment one. Publication is a separate canonical atomic
word outside segments. Descriptor acquisition copies bounded plain bytes into
a live local object and validates them before constructing a Snapshot.

Used-end bookkeeping is writer-private, not a read lookup container. Ends
include metadata, required padding, payloads and descriptors, and advance only
on successful allocation. Rollover retains the actual partial end. Rewind
restores it and discards later entries. Abandonment keeps the base publication;
new work starts from its mark and reuses retained same-capacity segments.
Unreachable failed-initialization allocations may remain private until rollback;
no reference is returned for them.

## Provider handshake for heap and mapped bindings

The Space facade is a copyable handle to a stable shared context. Its current
substitutable operations are:

| Operation | Contract |
| --- | --- |
| context, context_handle, pin | Stable context and process-private lifetime pin. |
| identity, capacity | Semantic space identity and one configured SegmentSize. |
| view(context, number) | Validated body bounds, physical capacity, segment number, tier and sealing metadata; perform required attachment/admission and propagate original failures. |
| optional address(context, number, offset) | Unchecked admitted lookup: one base load plus addition, with the normal cold admission path on a miss. |
| create(context, number, size) | Whole fixed-capacity creation, without replacing existing segments. |
| locate(address) | Bounded registration lookup yielding context, segment and offset. |
| publication(context) | Atomic publication outside segment bodies. |
| register_allocation, allocation_at | Bounded provider-side holder lookup for this binding's private allocation prefix. |
| optional prepare_publication(context) | Fallible provider work before the hook; visibility itself performs no fallible provider work. |
| allocation_view(context, number) | Optional prepared-capacity lookup without a cold filesystem probe. |
| begin_write(context, mark) | Optional writer-entry refresh/revocation before mutation. |
| check_current(context) | Optional current readiness/replacement checks surrounding publication capture. |
| observe_snapshot(context, mark) noexcept | Optional monotone frontier observation; no protection or I/O work. |
| prepare_publication(context, generation, mark, span<FrozenExtent>) | Selected sealing-provider preparation; copies exact retained extents and performs fallible revocation before the visibility hook. |
| publication_succeeded(context) noexcept | Dispatch already-prepared seal jobs after visibility, with no allocation or failure. |
| abandon_publication(context) noexcept | Quarantine native writer access after abandoned protection preparation; retained reads survive. |

Heap uses a direct segment index and seven-digit address-page table. Address
registration may allocate; following an admitted pointer does not. The private
holder index uses one pointer per eight capacity bytes, separately from stored
bytes; this simple heap bookkeeping is not a production memory optimum.
Registrations disappear when the final context pin is destroyed.

The three sealing callbacks form the `SealingProvider` concept. Heap retains
the simple optional preflight path and advertises no sealing. Mapped implements
the exact-extent callbacks and native protection/retry/quarantine protocol;
see its [selected API](../../gyldan-mapped/dev-docs/API.md) and validation.

The mapped provider uses a process-private `AllocationIndex`. Each bit marks
the start of an allocation payload at an eight-byte offset. Summary levels
mark nonempty groups of 64 bits. A 4 MiB segment uses 8,323 atomic words
(65 KiB plus 24 bytes on the supported targets), allocated at admission.
This changes neither the segment format nor the journal.

A lookup checks the current and preceding words first. For longer spans it
searches the summary levels. The candidate header must describe a payload
containing the requested byte and fitting in the view. On a miss, the reader
can extend the validated prefix without allocating. A shorter sealed view
revalidates from its first object when the prefix extends past its end.
Writers register new starts directly and invalidate the reused suffix after
rewind. Detaching a mapping clears the index.

`initialize_database_image` builds the initial descriptor and encoded publication
in a private image before its provider names the file. `Snapshot::candidate`
is an owner-only reconstruction capture and grants no current readiness.

## Explicit remaining scope

`HeapSegments::sealing_supported == false`; heap does not simulate durable
completion. Mapped advertises sealing and owns its files, CRC records and
native worker. Generations still implements no OS call, mapping, journal I/O,
trimming, resizing or reclamation. The provider's native results and language
object-lifetime boundary are reported separately from heap construction proof.

The exported testing/model.h suite verifies retained views, abandonment, roots,
empty commits and stored references through a world's lifecycle. Local tests
cover atomics, failures, ledgers, replay, concurrency and allocation-free reads.
`testing/provider_model.h` additionally runs pointer atomics/identity, maximum
alignment, deterministic rewind/reuse, frozen-candidate retry, lifetime pins
and concurrent whole publication over both heap and native mapped worlds.
Optional radix-map binding tests run over both store policies. Engine/Shared
journal/recovery composition remains a downstream integration obligation.
