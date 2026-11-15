# gyldan-generations: requirements

Status: 16 November 2026. Requirements, with proposed interfaces. A signature
marked *proposed* is a starting point for review, not a decision.

## Purpose

gyldan-generations is one store: the one a gyldan database actually runs on.
It keeps objects in **segments**, numbered runs of bytes, and publishes each
committed state as an immutable **generation** with a single atomic store.
Any number of readers follow generations with no lock while one writer builds
the next.

It is written over a **segment space**: anything that can say where a
numbered segment's bytes are. It uses no file itself. Two segment spaces
exist:

- heap segments, in ordinary memory, supplied here;
- segment files that several processes map, supplied by
  [gyldan-mapped](../../gyldan-mapped/dev-docs/REQUIREMENTS.md).

That is what lets the same database code run in one process with nothing on
disk, or shared between processes.

## Where it sits

- **Uses:** [gyldan-store](../../gyldan-store/dev-docs/REQUIREMENTS.md),
  whose definition it meets, and
  [gyldan-base](../../gyldan-base/dev-docs/REQUIREMENTS.md).
- **Used by:** gyldan-engine, gyldan-memory and gyldan-mapped. See
  [the repository map](../../dev-docs/repo-map.md).
- **Rules for the code:**
  [C++ coding standards](../../dev-docs/CPP_CODING_STANDARDS.md).

## Requirements

### General

- **GEN-1.** It uses no file, no lock primitive and no operating-system call.
  Everything of that kind is a collaborator supplied from outside.
- **GEN-2.** It is header-only templates over the segment space and the
  writer's lock.
- **GEN-3.** It names no idea of the model.
- **GEN-4.** It meets the `AllocationStore` definition of gyldan-store, and
  passes that repository's conformance suite, on every segment space. In that
  definition's words: the open transaction is this repository's commit, a
  published transaction is a snapshot of a generation, and the reference to a
  fixed object is the segment pointer.

### Segment pointers

- **GEN-10.** A segment pointer names a place as a segment number and a byte
  offset within that segment. It never holds an address, so it is valid in
  every process, each of which may have the segment at a different address.
- **GEN-11.** There are two forms, and converting between them loses nothing.
  - The **stored** form is what an object in a segment holds: one 64-bit
    word, big-endian, with the segment number in the top 16 bits and the
    offset in the low 48. Zero is null, so zero-filled memory holds null
    pointers.
  - The **runtime** form is held outside segments. It is the segment and an
    offset, copies freely, and compares and orders by segment space, segment
    number and offset, never by address.
- **GEN-12.** A stored pointer means something only where it is stored: its
  segment number is resolved in the segment space that owns the memory the
  pointer itself is in. So it cannot be copied. It is read into an address or
  into a runtime pointer, and it has no constructor that writes, so it is
  valid in segment bytes as they are.
- **GEN-13.** A stored pointer finds its segment space from its own address,
  through a table from an address to the segment that holds it. Following one
  therefore takes no parameter.
- **GEN-14.** The stored word is read, written, exchanged and
  compare-exchanged with one atomic instruction each, acquire to read and
  release to write by default. The implementation asserts at compile time
  that this is lock-free.
- **GEN-15.** The packing of the word is known only inside the pointer type.
  Offset zero is never a valid target: it is a segment's own header.
- **GEN-16.** A segment pointer is not transactional. Its target is written
  once and has one copy, so there is never a choice of copy to make.
- **GEN-17.** The fixed reference this repository supplies to gyldan-store's
  definition wraps a segment pointer. It takes the transaction, as that
  definition requires, and uses it only in the checked form: to refuse a
  pointer above what that transaction had allocated, and to refuse an
  assignment into memory a published transaction can reach.
- **GEN-18.** The table from an address to its segment is a collaborator. Heap
  segments supply their own. gyldan-mapped supplies the one for segment
  files.

### Following a pointer

- **GEN-20.** Following a pointer is checked or unchecked by a compile-time
  choice. The checked form refuses a pointer that:
  - names a segment the space does not have;
  - points into a segment's headers;
  - points, in whole or part, past the bytes the segment holds;
  - is not aligned for its type;
  - points above what the reader's generation had allocated;
  - breaks the tier rule (GEN-71).
- **GEN-21.** Each refusal has a named reason.
- **GEN-22.** A successful follow, checked or not, allocates no memory, builds
  no text, and does no search that grows with the number of segments or the
  size of the database. Text describing a fault is built only when the fault
  is raised.
- **GEN-23.** The unchecked form costs no more than a load of the segment's
  base and an addition.

### Segments and allocation

- **GEN-30.** Objects are allocated upwards from a mark: a segment and the
  first free offset in it. An allocation that does not fit in the current
  segment moves to the next segment number.
- **GEN-31.** Every allocation is zero-filled and aligned to at least eight
  bytes.
- **GEN-32.** Where an allocation lands depends only on the mark it starts
  from, the sequence of sizes and alignments asked for, and the configured
  segment size. This is what makes a rebuild from the same input give the
  same bytes.
- **GEN-33.** A commit allocates only above the mark of the generation it
  builds on, so nothing it writes is where any published generation reads.
- **GEN-34.** A commit can give back what it allocated above an earlier mark
  of its own.
- **GEN-35.** A segment has a fixed size and is made whole. This repository
  never asks for one to grow.
- **GEN-36.** Nothing is freed while a database is open.

### Sealing

- **GEN-90.** One segment of a tier is writable at a time. Every allocation
  goes into it. Nothing writes into an earlier segment.
- **GEN-91.** When an allocation does not fit in the writable segment, that
  segment is sealed and the next one becomes the writable one.
- **GEN-92.** A sealed segment is never written again. The checked form
  refuses a write into one.
- **GEN-93.** Where a segment is sealed depends only on the sequence of
  allocations (GEN-32). Replaying the same changes seals at the same places.
- **GEN-94.** What a seal records, and making it durable, is the segment
  space's job. This repository tells the space which segment to seal and
  asks it whether a segment is sealed.

### Generations

- **GEN-40.** Every committed state is a generation, reached from one
  descriptor. A descriptor is written once, by the commit that makes it,
  before it is published, and never again.
- **GEN-41.** A descriptor holds its generation number, the descriptor before
  it, the allocation mark, and a fixed number of root slots.
- **GEN-42.** A root slot holds one segment pointer whose meaning belongs to
  whoever uses the slot. This repository gives the slots no meaning.
- **GEN-43.** A new database has its first generation published from the
  moment it exists. There is never a database with nothing published.
- **GEN-44.** Publishing is one release store of the new descriptor's pointer
  into the publication word. A reader sees the generation before or the one
  after, never a mixture.
- **GEN-45.** The publication word is written on every commit, so it is not
  in a segment. It is in a place of its own that is never sealed or made
  read-only.

### Readers

- **GEN-50.** A reader takes a generation with one acquire load of the
  publication word and reads everything through that generation.
- **GEN-51.** A reader takes no lock, writes nothing shared, and never makes
  the writer wait.
- **GEN-52.** A reader can also take an earlier generation by following the
  chain of descriptors.
- **GEN-53.** A reader in the checked form follows no pointer above its own
  generation's mark, since a later or abandoned commit may be using that
  space.

### The writer

- **GEN-60.** One writer writes a database at a time, in any process. The
  lock that ensures this is a collaborator: a type that takes the lock when
  constructed, refuses when another holds it, and releases when destroyed.
- **GEN-61.** A writer holds the lock either for its whole life or only
  between an explicit hold and release, by a named choice.
- **GEN-62.** A writer has one commit open at a time. The commit builds on the
  newest published generation, which nothing else can replace while the lock
  is held.
- **GEN-63.** Publishing offers the caller one step between "the new
  generation is fully built" and "the new generation is visible". The caller
  uses it to make its own record of the change durable. If that step fails,
  nothing is published.
- **GEN-64.** A commit that is destroyed or abandoned leaves the published
  generation as it was. Its space is reused by the next commit.
- **GEN-65.** A commit writes only objects it allocated. The checked form
  refuses a write to anything a published generation can reach.

### Tiers

- **GEN-70.** Every segment has a tier. Tiers are independent of each other:
  each has its own series of transactions, and what one tier commits never
  changes what another tier reads.
- **GEN-71.** A stored pointer may point into any segment of its own tier. It
  does not point into another tier. The checked form enforces this when a
  stored pointer is written, from the segment the pointer is in and the
  segment of its target.
- **GEN-72.** No data structure spans tiers. A tree, list, map or table lives
  wholly in one tier. Two tiers cannot share a structure without becoming
  entangled: a change to a shared object in one tier's transaction would
  either show through to the other tier, which then has no stable state, or
  force the two tiers to share object ids and agree on every copy and
  removal, which ties their transactions together.
- **GEN-73.** A tier may refer to the state of one other tier that it is
  built on, through one named link to a published transaction of that tier.
  That link is the only thing that crosses a tier, and it points only
  downwards: a tier is never changed, or kept alive, on account of a tier
  built on it. So a lower tier can be shared and kept read-only, and a higher
  tier can be thrown away with nothing else changed.
- **GEN-74.** A pointer type can carry a further rule of its own, checked in
  the same place as GEN-71.

### Heap segments

- **GEN-80.** It supplies a segment space in ordinary memory, with the same
  layout of headers and objects as a file-backed one, so that the same
  pointers are valid or refused in both.
- **GEN-81.** A heap segment is made whole, at a fixed size, and is sealed, as
  a file-backed one is. A write into a sealed heap segment is refused in the
  checked form.
- **GEN-82.** Every test of this repository runs on heap segments. The same
  tests run again on segment files in gyldan-mapped.

## Interface (proposed)

Namespace `gyldan::generations`. Typed numbers this repository owns:

```cpp
class SegmentNumber    : public base::TypedNumber<SegmentNumber, std::uint16_t>;   // first(), next(), is_last()
class GenerationNumber : public base::TypedNumber<GenerationNumber, std::uint64_t>; // first(), next()
class Tier             : public base::TypedNumber<Tier, std::uint16_t>;             // lowest(), above()
class RootSlot         : public base::TypedNumber<RootSlot, std::uint8_t>;          // at(index), every()
```

Pointers:

```cpp
template<class T, CheckPolicy Check = Checked>
class SegmentPtr {                         // the runtime form (GEN-11)
public:
    constexpr SegmentPtr() noexcept;                                  // null
    explicit SegmentPtr(T* target);                                   // finds the segment that holds it
    constexpr bool is_null() const noexcept;
    constexpr SegmentNumber segment() const noexcept;
    constexpr base::ByteOffset offset() const noexcept;
    T* get() const;                                                   // one load and an add
    T* operator->() const;
    T& operator*() const;
    template<class U> constexpr SegmentPtr<U, Check> as() const noexcept;
    friend bool operator==(const SegmentPtr&, const SegmentPtr&) noexcept;
    friend std::strong_ordering operator<=>(const SegmentPtr&, const SegmentPtr&) noexcept;   // never by address
};

template<class T, class Rule = AnyTarget, CheckPolicy Check = Checked>
class StoredSegmentPtr {                   // the stored form (GEN-11, GEN-12)
public:
    StoredSegmentPtr() = default;                                     // writes nothing
    StoredSegmentPtr(const StoredSegmentPtr&) = delete;
    StoredSegmentPtr& operator=(const StoredSegmentPtr&) = delete;

    T* load(std::memory_order = std::memory_order_acquire) const;     // GEN-13: no parameter
    SegmentPtr<T, Check> locate(std::memory_order = std::memory_order_acquire) const;
    void store(T* target, std::memory_order = std::memory_order_release);   // GEN-71, and Rule
    void store(const SegmentPtr<T, Check>&, std::memory_order = std::memory_order_release);
    void store(std::nullptr_t, std::memory_order = std::memory_order_release) noexcept;
    T*   exchange(T* target, std::memory_order = std::memory_order_acq_rel);
    bool compare_exchange(T*& expected, T* desired);

    T* operator->() const;
    T& operator*() const;
    explicit operator bool() const noexcept;
};
// Rule supplies an extra check applied in the checked form (GEN-74), given the
// segment the pointer is in and the segment of its target.

// From an address to its segment (GEN-13, GEN-18)
template<class Table>
concept AddressTable = requires(const void* address) {
    { Table::segment_of(address) } -> std::same_as<const SegmentRecord*>;
};
```

The segment space, which gyldan-mapped and the heap segments here both meet:

```cpp
class SegmentView {            // where one segment is in this process, or that it is unknown
public:
    static constexpr SegmentView unknown() noexcept;
    constexpr bool is_known() const noexcept;
    constexpr base::ByteOffset first_object() const noexcept;
    constexpr base::ByteOffset end() const noexcept;
    constexpr Sealing sealing() const noexcept;                  // writable, sealed
    constexpr Tier tier() const noexcept;
    constexpr std::byte* address(base::ByteOffset) const noexcept;
};

template<class Space>
concept SegmentSpace = requires(const Space& space, SegmentNumber number) {
    { space.view(number) } -> std::same_as<SegmentView>;
};

template<class Space>
concept WritableSpace = SegmentSpace<Space> &&
    requires(Space& space, SegmentNumber number, base::ByteCount size) {
        { space.create_segment(number, size) } -> std::same_as<SegmentView>;   // whole, at this size
        { space.seal_segment(number) } -> std::same_as<SegmentView>;           // GEN-91, GEN-94
    };

template<class Space>
concept DatabaseSpace = SegmentSpace<Space> && requires(const Space& space) {
    { space.publication() } -> std::same_as<const Publication&>;   // GEN-44, GEN-45
};

template<class T, SegmentSpace Space>
T* resolve(const Space&, SegmentNumber, base::ByteOffset);   // for code that has a space and no pointer
```

Allocation and generations:

```cpp
class AllocationMark {         // a segment and the first free offset in it
public:
    static constexpr AllocationMark start() noexcept;
    constexpr SegmentNumber segment() const noexcept;
    constexpr base::ByteOffset next_free() const noexcept;
    friend constexpr std::strong_ordering operator<=>(const AllocationMark&, const AllocationMark&) noexcept;
};

template<class T>
struct Allocation { SegmentPtr<T> pointer; T* address; };

template<DatabaseSpace Space>
class Snapshot {               // a reader: one generation
public:
    static Snapshot latest(const Space&);
    static Snapshot of(const Space&, SegmentPtr<GenerationDescriptor>);
    GenerationNumber generation() const noexcept;
    SegmentPtr<GenerationDescriptor> previous() const noexcept;
    AllocationMark allocation_mark() const noexcept;
    template<class T = std::byte> SegmentPtr<T> root(RootSlot) const noexcept;
};
```

The writer:

```cpp
template<class Lock>
concept WriterExclusion = std::destructible<Lock>;   // made from whatever names the lock

enum class WriterLocking { for_life, on_demand };
enum class WriterHolding { held, not_held };

template<DatabaseSpace Space, WriterExclusion Lock>
class Writer {
public:
    Snapshot<Space> latest() const;
    void hold();
    void release();
    WriterHolding holding() const noexcept;

    class Commit {
    public:
        const Snapshot<Space>& base() const noexcept;
        GenerationNumber generation() const noexcept;       // the number it will publish

        AllocationMark mark() const noexcept;
        void rewind(AllocationMark to);

        template<class T = std::byte> SegmentPtr<T> root(RootSlot) const noexcept;
        template<class T> void set_root(RootSlot, SegmentPtr<T>);

        GenerationNumber publish();
        template<std::invocable BeforeVisible>
        GenerationNumber publish(BeforeVisible&&);          // GEN-63
        void abandon();
    };

    Commit begin();
};
```

Heap segments and errors:

```cpp
class HeapSegments {           // meets WritableSpace and DatabaseSpace
public:
    static HeapSegments database();     // with its first generation published
};

enum class PointerFault {
    offset_zero, offset_too_large, unknown_segment, inside_headers,
    past_committed_bytes, misaligned, beyond_generation, published, tier_violation,
};
class InvalidPointer : public std::logic_error {
public:
    PointerFault fault() const noexcept;
};
```

## Tests required

- gyldan-store's conformance suite, on heap segments.
- Pointers: every fault of GEN-20 provoked and named; the stored word's
  atomic behaviour; null in zero-filled memory.
- Allocation: alignment, rollover to the next segment, rewinding, reuse after
  an abandoned commit, and GEN-32 by running the same calls twice.
- Generations: a chain of commits; a reader that holds an old generation
  while many more are published; an abandoned commit invisible to all.
- The writer: a second writer refused; the step of GEN-63 failing leaves
  nothing published.
- Tiers: a pointer to a higher tier refused when stored.
- A check that a successful follow allocates nothing (GEN-22).
- Every one of these runs on heap segments here and is run again on segment
  files by gyldan-mapped.

## Out of scope

- Files, mapping, growth of a file, and locks:
  [gyldan-files](../../gyldan-files/dev-docs/REQUIREMENTS.md) and
  [gyldan-mapped](../../gyldan-mapped/dev-docs/REQUIREMENTS.md).
- Copied objects reached by an unchanging reference:
  [gyldan-object-table](../../gyldan-object-table/dev-docs/REQUIREMENTS.md),
  which is written against this repository's fixed objects.
- Making a change durable. GEN-63 gives the caller the moment to do it.
- Reclaiming space.
- Readers in other processes noticing that a database's files were replaced:
  gyldan-mapped.

## Open decisions

1. **The form of the one link between tiers** (GEN-73): a pointer of a
   special kind, or an identity (the lower tier and the number of its
   transaction) that is looked up. Also undecided: whether, within a tier, a
   pointer may only point to earlier data.
