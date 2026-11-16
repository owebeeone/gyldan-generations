# gyldan-generations: requirements

Status: 16 November 2026. Requirements, with proposed interfaces. A signature
marked *proposed* is a starting point, not a decision.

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
- **Used by:** gyldan-engine, gyldan-memory, gyldan-mapped and
  gyldan-shared. See
  [the repository map](../../dev-docs/repo-map.md).
- **Rules for the code:**
  [C++ coding standards](../../dev-docs/CPP_CODING_STANDARDS.md).

## Requirements

### General

- **GEN-1.** It uses no file, no operating-system lock and no
  operating-system call. Everything of that kind is a collaborator supplied
  from outside. The one lock it supplies itself is for a database in process
  memory (GEN-83).
- **GEN-2.** It is header-only templates over the segment space and the
  writer's lock.
- **GEN-3.** It names no idea of the model.
- **GEN-4.** It meets the `AllocationStore` definition of gyldan-store, and
  passes that repository's conformance suite, on every segment space and in
  both forms of checking. In that definition's words: the open transaction is
  this repository's commit, a published transaction is a snapshot of a
  generation, a transaction's number is its generation's number given as
  gyldan-store's transaction number, and the reference to a fixed object
  wraps the segment pointer and takes the transaction (GEN-17). The store
  says it is built for checking exactly in the checked form (GEN-20). What
  that definition requires of every store, it does in both forms. What that
  definition requires only of a store built for checking, it does in the
  checked form, with the reasons gyldan-store names.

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
    number and offset, never by address. A null pointer equals every other
    null pointer and orders before every pointer that is not null.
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
  assignment into memory a published transaction can reach. Each of the two
  is refused with the reason gyldan-store names for it: a reference that has
  no object in the transaction given, and a holder that is not the
  transaction's own. In the unchecked form the fixed reference does not look
  at the transaction, which that definition allows for a fixed reference.
- **GEN-18.** The table from an address to its segment is a collaborator. Heap
  segments supply their own. gyldan-mapped supplies the one for segment
  files.
- **GEN-19.** A runtime pointer can be made from a segment and an offset.
  Making one at offset zero, or at an offset of 2^48 or more, is refused, each
  with its own named reason.
- **GEN-110.** A runtime pointer has a hash, so that it can be a key in an
  unordered container. The hash agrees with its equality and is made from the
  segment space, the segment number and the offset, never from an address.
- **GEN-111.** A runtime pointer converts, with no cast, to a pointer to a
  type its own target type converts to, such as the same type made constant,
  and to the other form of checking. Pointers of the checked and the
  unchecked form compare and order with each other.

### Following a pointer

- **GEN-20.** Following a pointer is checked or unchecked by a compile-time
  choice. The checked form refuses a pointer that:
  - names a segment the space does not have;
  - points into a segment's headers;
  - points, in whole or part, past the bytes the segment holds;
  - is not aligned for its type;
  - points above what the reader's generation had allocated;
  - breaks the tier rule (GEN-71);
  - breaks the pointer's own rule (GEN-74).
- **GEN-21.** Every refusal the checked form makes has its own named reason,
  whether on following a pointer, on writing one (GEN-24) or on writing into
  a sealed segment (GEN-92).
- **GEN-22.** Following a pointer whose target segment is already available
  through that pointer's own segment-space provider, checked or not, allocates
  no memory, builds no text, and does no search that grows with the number of
  segments or the size of the database. Available means mapped and admitted
  for access after any existing
  provider-required first-use integrity validation; another open's mapping
  alone does not make this provider ready. On first access the provider may
  attach an existing segment to its own open and perform that required
  validation, including when the segment is already physically mapped. This
  first-use admission may perform the necessary resource work and allocation;
  failure propagates as the provider's exception in both checking forms.
  This exception permits no unrelated first-read cache allocation. Successful
  following builds no diagnostic text; text describing a fault is built only
  when the fault is raised. Callers need not prepare mappings explicitly or
  map the whole database before following pointers.
- **GEN-23.** Following a runtime pointer in the unchecked form costs no more
  than a load of the segment's base and an addition. Following a stored
  pointer in the unchecked form costs no more than one atomic load of the
  word, the lookup of its own segment from its address (GEN-13), and the
  lookup of the target segment's base. These cost bounds apply when the
  target segment is already available as GEN-22 defines; required provider
  attachment and first-use admission have the additional work described there.
- **GEN-24.** Writing a stored pointer is checked by the same compile-time
  choice. The checked form refuses a store, an exchange or a
  compare-exchange, each refusal with its own named reason, when:
  - the stored pointer is not itself inside a segment;
  - the target, given as an address, is not inside any segment;
  - the target is in another segment space than the stored pointer, whether
    it is given as an address or as a runtime pointer;
  - the target would be refused on following (GEN-20).

  The checked form also refuses following a stored pointer that is not itself
  inside a segment.
- **GEN-25.** Making a runtime pointer from an address that no segment holds
  is refused, with a named reason, in the checked form and in the unchecked
  form alike.
- **GEN-26.** A store, an exchange or a compare-exchange that is refused
  leaves the stored word as it was.
- **GEN-27.** Dereferencing a null pointer, runtime or stored, is refused in
  the checked form with its own named reason. Reading a null pointer as an
  address gives a null address in both forms.
- **GEN-28.** A runtime pointer keeps naming the same object when the space
  takes its segment away and gives it back at another address, because it is
  followed through the space each time. While the space does not have the
  segment and reports it absent instead of attaching it (GEN-22), following
  the pointer is refused in the checked form (GEN-20).
- **GEN-29.** Which form a pointer has when none is named is chosen by the
  build. Both forms can be used side by side in one program. No pointer
  operation of the unchecked form throws, except making a runtime pointer
  (GEN-19, GEN-25) and propagating a provider failure from required attachment
  or first-use admission (GEN-22). Access that can trigger either must not
  declare an unconditional `noexcept`, including direct runtime/stored pointer following
  and the fixed-reference wrappers. This does not enable checked pointer
  validation in the unchecked form. Existing provider integrity validation
  still applies in both forms, with its own named damage errors. A provider
  I/O failure is not converted into an absent-segment or damaged-pointer refusal; those remain distinct
  from failure to attach or validate an existing segment.

### Segments and allocation

- **GEN-30.** Objects are allocated upwards from a mark: a segment and the
  first free offset in it. An allocation that does not fit in what is left of
  the mark's segment moves to the next segment number, and that segment is
  made if the space does not have it.
- **GEN-31.** Every allocation is zero-filled, and is aligned to the
  alignment asked for and to at least eight bytes. Its address is aligned so,
  not only its offset, on every segment space, for alignments up to 4096
  bytes. Zero filling covers the allocation and its required metadata or
  deterministic padding, not the segment's entire unused body. Creating,
  retaining or rewinding a segment does not scrub its unused pages; reused
  ranges are initialized when allocated again (GEN-34).
- **GEN-32.** Where an allocation lands depends only on the mark it starts
  from, the sequence of sizes and alignments asked for, and the configured
  segment size. It does not depend on what a rewound or abandoned commit did
  before, or on what the space has made ahead. This is what makes a rebuild
  from the same input give the same bytes.
- **GEN-33.** A commit allocates only above the mark of the generation it
  builds on, so nothing it writes is where any published generation reads.
- **GEN-34.** A commit can give back what it allocated above an earlier mark
  of its own, by rewinding to that mark. After a rewind the same allocations
  land at the same places, zero-filled, including in a segment the commit had
  rolled into. Rewind restores its per-segment used extents as well as its
  mark, so discarded allocations do not enlarge a later seal (GEN-94).
- **GEN-35.** In the first build, every segment of one independently written
  tier is made whole at that tier's configured fixed capacity. Its physical
  storage keeps that full size throughout allocation, rewind, abandonment and
  sealing. This repository never asks for growth or shrinkage. Physical tail
  trimming and automatic larger-segment creation are deferred; neither is a
  prerequisite for the first build.
- **GEN-36.** No allocated object or retained historical state is freed while
  a database is open. The first build also retains the unused physical tail
  of a sealed segment; there is no truncation worker.
- **GEN-37.** The first build declares one payload-size maximum for the
  tier's configured capacity and layout, accounting for headers, required
  allocation metadata and the worst supported alignment up to 4096 bytes.
  Every nonzero size up to that maximum must fit an empty configured segment
  at every supported alignment; there is no smaller hidden limit for stricter
  alignment or a larger advertised limit for weaker alignment. Refuse a size
  above that maximum with gyldan-store's `AllocationRefused` reason `too_large`,
  before changing the mark, used extents, roots or segment state, and without
  creating a file or segment. The maximum is configuration-specific, not the
  representation's maximum segment size.
  Automatic creation of a larger segment for that allocation is deferred.
  No additional numeric or fractional object-size limit is selected. This
  limits one allocation, not a transaction: a commit may contain many supported
  allocations and roll into multiple same-capacity segments.
- **GEN-38.** These allocations are refused, in both forms of checking, each
  with the named reason gyldan-store's definition gives it (STORE-29 there):
  - one of zero bytes;
  - one above the uniform configured payload maximum of GEN-37, reported as
    `too_large` even if a larger representable segment could hold it;
  - one asking for an alignment above 4096 bytes;
  - one that needs a new segment when no segment number is left, which is
    that definition's "no room left".

  The error is gyldan-store's, so a structure sees the same refusal on this
  store as on any other. The mark moves only when an allocation succeeds. A
  refused allocation leaves it where it was.
- **GEN-39.** A rewind to a mark below the one the commit started from, or
  above its current mark, is refused with a named reason and changes nothing.
- **GEN-112.** An allocation mark can be made from a segment and an offset.
  Making one whose offset is inside the segment's headers, or beyond what a
  pointer can name, is refused with a named reason.

### Sealing

- **GEN-90.** The writable segments of a tier are the one that holds the
  published allocation mark and those the open commit has rolled into above
  it. Every allocation goes into one of them. Nothing allocates or writes
  object data into a segment below the one that holds the published mark.
- **GEN-91.** A segment is sealed when a commit is published, not when an
  allocation rolls over. On publication, every segment of the tier that lies
  wholly below the segment of the published allocation mark is sealed. A
  segment the open commit has allocated into is not sealed.
- **GEN-92.** A logically sealed segment's body is never written again. The
  checked form refuses a write into that body, with its own named reason.
  This immutability does not prohibit the segment space from completing its
  kind-owned header seal record after publication, including asynchronously
  (GEN-94). That completion changes no object data and does not reopen the
  segment for allocation or mutation.
- **GEN-93.** Which segments are sealed depends only on the published
  allocation mark, and so only on the sequence of published allocations
  (GEN-32). Replaying the same changes seals the same segments.
- **GEN-94.** Keeping a seal, and making it durable, is the segment space's
  job. This repository tells the space which segment to seal and the number
  of the generation whose publication sealed it, plus that segment's exact
  retained used end, and asks the space whether
  a segment is sealed. The space records that number in the seal. Every
  segment that one publication seals is given the same number. It tells the
  space only after the store that publishes, so a publication that fails
  seals nothing. The shape of the call is stated here, in `WritableSpace`,
  and every segment space meets it. Logical sealing and durable completion
  are separate: the space may finish its seal record later, without changing
  the generation number or the immutable body. File-backed completion and
  protection belong to gyldan-mapped and its file collaborator, not to this
  repository.

  The used end is an exclusive byte offset from the segment's beginning,
  at or above its first-object offset and no greater than its creation
  capacity. The body content length is the used end minus the first-object
  offset; headers are retained separately. The allocator tracks this end for
  every segment touched by the commit, including required allocation metadata,
  alignment padding and descriptors. It includes all retained allocations of
  published generations, historical ones included, not only objects reachable
  from the newest roots. Rejected, rewound or abandoned speculative ranges
  do not increase it. A rollover can therefore leave unused bytes below the
  segment's creation capacity. Freeze these per-segment extents before
  publication and pass them with the original sealing generation. Neither
  a last-write scan nor the final frontier alone determines these extents.
  If a notification is lost, deterministic allocation replay can reconstruct
  the original extent and generation; the provider leaves seal completion
  pending until the exact values are available rather than guessing.
- **GEN-95.** A commit that rewinds below a rollover, or is abandoned after
  one, leaves every segment it allocated into writable. The next commit
  starts from the same published mark and uses the same space again,
  including whole segments the earlier commit rolled into. Abandonment
  restores the published per-segment used extents; prior speculative writes
  cannot enlarge a later committed extent. Existing segment
  files are retained; abort alone does not remove or recreate them. Later
  commits may continue allocating in the earlier segment before one finally
  needs to advance into a retained next segment. That segment is then reused;
  it is created only if absent (GEN-30). Allocated ranges are zero-filled as
  GEN-31/34 require. One fixed configuration per tier makes a retained next
  segment reusable at that capacity. A different capacity is a configuration
  mismatch to refuse, not a reason to resize or replace a segment. The future
  varying-capacity case is deferred; ordinary abort has no file disposal path.
- **GEN-96.** The number in a seal says where rebuilding resumes. Everything
  that the commits of the generations before that one allocated, their
  descriptors included, lies in sealed segments. That generation's own
  descriptor lies above them. So whoever rebuilds what lay above the sealed
  segments resumes at the generation the newest seal names. Part of what
  that generation's own commit allocated can lie in the segments it sealed;
  applied again from the same mark, it allocates the same places (GEN-32).

### Generations

- **GEN-40.** Every committed state is a generation, reached from one
  descriptor. A descriptor is written once, by the commit that makes it,
  before it is published, and never again.
- **GEN-41.** A descriptor holds its generation number, the descriptor before
  it, the allocation mark, and 16 root slots. Every word of it is stored
  big-endian. Naming a root slot beyond the last is refused with a named
  reason.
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
- **GEN-46.** A commit starts with the root slots of the generation it builds
  on. A slot it does not set holds the same pointer in the generation it
  publishes. A commit that sets nothing and allocates nothing still publishes
  a new generation, with the next number and the same roots.
- **GEN-47.** The first generation has the first generation number, no
  descriptor before it, the starting allocation mark and every root slot
  null. Every later generation has the number after that of the generation
  it was built on, and names that generation's descriptor as the one before
  it.
- **GEN-48.** A generation's allocation mark lies above its own descriptor,
  so the generation's reader can follow a pointer to it. A commit that
  changes nothing allocates its descriptor and nothing else. The first
  generation's descriptor, which no commit allocates, can be followed by the
  reader of every generation.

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
- **GEN-54.** Taking a generation is validated, on every segment space and in
  both forms of checking. It is refused as damage, with a named reason of
  gyldan-base's shared error (BASE-65 there): an absent value when the
  publication word is null; a value outside what its place allows when the
  publication word or a descriptor pointer given directly names no segment
  the space has; and an unknown kind when the bytes named are not a
  descriptor that a commit wrote. Zero-filled memory is not a descriptor. A
  descriptor that has no descriptor before it and is not the first
  generation's, or the reverse, is not a descriptor either. A provider failure
  while admitting a known descriptor segment (GEN-22) propagates unchanged;
  an I/O failure is not reported as absent or damaged descriptor bytes, and
  a provider integrity failure retains its named damage reason.
- **GEN-55.** A reader can get the pointer to its own generation's
  descriptor, and take that same generation again from it later. It can also
  get all its root slots as one value that compares equal to another
  generation's exactly when every slot holds the same pointer.

### The writer

- **GEN-60.** One writer at a time writes a series of generations, in any
  process. The lock that ensures this is a collaborator: a type that takes
  the lock when constructed, refuses when another holds it, and releases when
  destroyed. Each part of a database that is written independently has its
  own series of generations (GEN-70), its own publication word and its own
  writer's lock, so writers of different parts can each have a commit open
  and can publish at the same time. This repository states what it asks of a
  lock and adapts none. It asks nothing about how a lock is named or made
  unless the writer is to take the lock itself (GEN-69), so a lock of any
  shape serves as it is once the caller holds it.
- **GEN-61.** A writer holds the lock either for its whole life or only
  between an explicit hold and release, by a named choice.
- **GEN-62.** A writer has one commit open at a time. The commit builds on the
  newest published generation, which nothing else can replace while the lock
  is held.
- **GEN-63.** Publishing offers the caller one step between "the new
  generation is fully built" and "the new generation is visible". The caller
  uses it to make its own record of the change durable. If that step fails,
  nothing is published. Whenever publishing fails, in that step or
  elsewhere, the commit stays open: the caller can publish again or abandon
  it.
- **GEN-64.** A commit that is destroyed or abandoned leaves the published
  generation as it was. Its space is reused by the next commit (GEN-95).
- **GEN-65.** A commit writes only objects it allocated. The checked form
  refuses a write to anything a published generation can reach.
- **GEN-66.** A commit says whether it is open, published or abandoned. Once
  it is no longer open, every operation that allocates, writes, rewinds, sets
  a root, publishes or abandons is refused with a named reason.
- **GEN-67.** A writer refuses misuse, each case with its own named reason:
  - beginning a commit while one is open, or without the lock;
  - taking the lock when it is already held, or when it is held for the
    writer's life;
  - releasing the lock while a commit is open, or when it is held for the
    writer's life.

  When another writer holds the lock, the lock's own refusal reaches the
  caller unchanged. The lock is free again when the writer that held it
  releases it or is destroyed.
- **GEN-68.** Publishing is refused with a named reason, and nothing is
  published, if the publication word no longer names the generation the
  commit was built on. This guards against a lock that failed to exclude
  another writer.
- **GEN-69.** A writer is made in one of two ways: from what names the lock,
  which it then takes itself, or from a lock the caller already holds. A
  writer made from a held lock borrows it: the caller keeps the lock, keeps
  it held for as long as the writer lives, and can give the same held lock
  to whatever else must write under it. Such a writer counts as holding the
  lock for its whole life (GEN-61). Only a writer that takes the lock itself
  requires that the lock can be made from one value that names it.
  The configured segment size, which has a default, and the choice of GEN-61
  are parameters. A writer given a segment size that no segment may have
  (GEN-102), or one that differs from an existing tier's fixed configuration,
  is refused with the named invalid-segment-size reason when it is made.

### Tiers

- **GEN-70.** Every segment has a tier. Tiers are independent of each other:
  each has its own series of transactions, and what one tier commits never
  changes what another tier reads. Each tier numbers its own generations, so
  the same number in two tiers names two unrelated generations. One process
  can hold generations of several tiers at once, and reads each through its
  own.
- **GEN-71.** A stored pointer may point into any segment of its own tier. It
  does not point into another tier, higher or lower. The checked form
  enforces this both when a stored pointer is written and when it is
  followed, from the segment the pointer is in and the segment of its target.
  A word that reached the memory some other way is therefore caught when it
  is followed.
- **GEN-72.** No data structure spans tiers. A tree, list, map or table lives
  wholly in one tier. Two tiers cannot share a structure without becoming
  entangled: a change to a shared object in one tier's transaction would
  either show through to the other tier, which then has no stable state, or
  force the two tiers to share object ids and agree on every copy and
  removal, which ties their transactions together.
- **GEN-73.** A tier may be built on other tiers: the one below it, the one
  below that, and so on down. What it keeps about each of them is plain
  data: which tier, and a number of one of that tier's transactions. That
  data is the only thing that crosses a tier. It is never a stored pointer
  (GEN-71), so nothing a tier holds is followed into another tier. Whoever
  reads the higher tier reads a lower one by taking a generation of that
  tier itself (GEN-50), each time a read starts. Which state of the lower
  tier that read then uses is decided by the plain data and by the reader,
  not by this repository. The dependence points only downwards: a tier is
  never changed, or kept alive, on account of a tier built on it. So a lower
  tier can be shared and kept read-only, and a higher tier can be thrown
  away with nothing else changed.
- **GEN-74.** A pointer type can carry a further rule of its own. The rule
  can reject a target type at compile time. In the checked form it is applied
  in the same places as GEN-71, when the pointer is written and when it is
  followed, after the built-in checks have passed, and it is given the
  segment the pointer is in, the segment of its target, and the target's
  offset and size. Its refusal reaches the caller unchanged. The unchecked
  form calls no rule.

### The segment space

- **GEN-100.** A segment space says, for a segment number, where that
  segment is available through this provider or that it does not have it. For a segment it
  has, it gives the base address, its configured capacity, where its readable
  object body starts and ends, whether it is sealed, and its tier. Offsets are
  relative to the segment's beginning. The provider validates that physical
  size equals configured capacity; a shortened file is not a valid first-build
  segment. Once the exact sealed extent is available the body end is the used
  end of GEN-94. Logical closure can be observed before that extent arrives:
  while the provider has validated the full physical size, its provisional
  body bound may remain the original capacity, with existing snapshot and
  allocation checks unchanged. This does not reopen writes. Allocation uses
  the configured capacity of an unsealed segment. Any segment space, in this repository
  or outside it, can make that answer. Providing a usable body view may attach
  an existing segment to this provider's open and finish its existing required
  first-use integrity validation (GEN-22). No usable body view escapes before
  that admission succeeds. Provider failure propagates rather than being
  returned as an unknown view. An unknown view represents an absent segment,
  not an I/O error or failed integrity check during admission.
- **GEN-101.** Making a segment whose number is taken is refused, and so is
  making one at a size no segment may have, each with its own named reason
  that is the same on every segment space. A creation that is refused leaves
  the number free for a later one.
- **GEN-102.** A segment's configured capacity is a whole number of size
  units, at least one unit and at most 2^48 bytes. The unit is one constant of
  this repository, so a chosen configuration has the same size on every
  segment space. The unit is a whole number of 64 KiB, the unit in
  which gyldan-files maps a file (FILES-49 there), so that a segment of any
  allowed size can be a mapped file. No segment space adds a rule of its own
  about sizes: a size that is allowed here can be made on every segment
  space.
  This is the supported configuration/representation domain. It does not
  authorize an individual allocation larger than the currently configured
  usable capacity (GEN-37), nor a larger segment within that tier.
- **GEN-103.** It offers, as named constants, the size unit, the smallest and
  the largest size a segment may have, and the default configured size. It
  answers whether a given size is one a segment may have. A caller can
  therefore refuse a size, and say which sizes are allowed, before it makes
  a writer or a segment.

### Heap segments

- **GEN-80.** It supplies a segment space in ordinary memory, with the same
  layout of headers and objects as a file-backed one, so that the same
  pointers are valid or refused in both.
- **GEN-81.** A heap segment is made whole, at a fixed size, and is sealed, as
  a file-backed one is. A write into a sealed heap segment is refused in the
  checked form. Its seal keeps the generation number it was given (GEN-94),
  and the space gives that number back when asked. It also retains the exact
  used end supplied for the seal and exposes that logical body bound, matching
  a file-backed provider. Its allocation remains at full physical capacity;
  no heap shrink is required.
- **GEN-82.** Every test of this repository runs on heap segments. The same
  tests run again on segment files in gyldan-mapped.
- **GEN-83.** It supplies the writer's lock for a database in process memory.
  That lock is a value in process memory: it takes no file and makes no
  operating-system call. It refuses a second holder in the same process with
  a named reason, and is free again when its holder is destroyed. It meets
  what GEN-60 asks of a lock, so a writer on heap segments is made with it.
  What the lock is taken on is a value that copies freely, and every copy
  names the same lock. Several users of one database in a process each keep
  a copy, one for each part written independently, and so exclude each
  other.
- **GEN-84.** A heap segment's base address is aligned to at least 4096
  bytes, the largest alignment an allocation can ask for (GEN-31).
- **GEN-85.** Heap segments can also be made with no generation published and
  no segments, for tests of allocation alone.

## Interface (proposed)

Namespace `gyldan::generations`. Typed numbers this repository owns:

```cpp
class SegmentNumber    : public base::TypedNumber<SegmentNumber, std::uint16_t>;   // first(), next(), is_last()
class GenerationNumber : public base::TypedNumber<GenerationNumber, std::uint64_t>; // first(), next()
class Tier             : public base::TypedNumber<Tier, std::uint16_t>;             // lowest(), above()
class RootSlot         : public base::TypedNumber<RootSlot, std::uint8_t>;          // at(index), every()
// RootSlot::at refuses an index beyond the last of the 16 slots (GEN-41).
```

Pointers:

```cpp
// DefaultCheck is Checked or Unchecked. The build chooses which, with a header
// selected by the include path (GEN-29). Unchecked operations have no pointer-
// validation exceptions except runtime construction (GEN-19, GEN-25), but any
// path that can attach or admit a target also propagates provider exceptions.
// Such access paths are not unconditionally noexcept in either form.

template<class T, CheckPolicy Check = DefaultCheck>
class SegmentPtr {                         // the runtime form (GEN-11)
public:
    constexpr SegmentPtr() noexcept;                                  // null
    explicit SegmentPtr(T* target);                                   // finds the segment that holds it (GEN-25)
    static SegmentPtr at(const SegmentRecord&, base::ByteOffset);     // GEN-19
    template<class U, CheckPolicy Other>                              // GEN-111: only where U* converts to T*
    constexpr SegmentPtr(const SegmentPtr<U, Other>&) noexcept;
    constexpr bool is_null() const noexcept;
    constexpr SegmentNumber segment() const noexcept;
    constexpr base::ByteOffset offset() const noexcept;
    T* get() const;                                                   // hot: base load + add; cold: GEN-22; null for null
    T* operator->() const;
    T& operator*() const;                                             // GEN-27
    template<class U> constexpr SegmentPtr<U, Check> as() const noexcept;
    // Null first, then by segment space, segment number and offset; never by address.
    template<class U, CheckPolicy Other>
    friend bool operator==(const SegmentPtr&, const SegmentPtr<U, Other>&) noexcept;
    template<class U, CheckPolicy Other>
    friend std::strong_ordering operator<=>(const SegmentPtr&, const SegmentPtr<U, Other>&) noexcept;
};
// std::hash<SegmentPtr<T, Check>> is supplied (GEN-110).
// SegmentRecord is what the address table holds for one segment: its space,
// its number, and what a SegmentView says of it.

template<class T, class Rule = AnyTarget, CheckPolicy Check = DefaultCheck>
class StoredSegmentPtr {                   // the stored form (GEN-11, GEN-12)
public:
    StoredSegmentPtr() = default;                                     // writes nothing
    StoredSegmentPtr(const StoredSegmentPtr&) = delete;
    StoredSegmentPtr& operator=(const StoredSegmentPtr&) = delete;

    T* load(std::memory_order = std::memory_order_acquire) const;     // GEN-13: no parameter
    SegmentPtr<T, Check> locate(std::memory_order = std::memory_order_acquire) const;
    void store(T* target, std::memory_order = std::memory_order_release);   // GEN-24, GEN-71, and Rule
    void store(const SegmentPtr<T, Check>&, std::memory_order = std::memory_order_release);
    void store(std::nullptr_t, std::memory_order = std::memory_order_release) noexcept;
    T*   exchange(T* target, std::memory_order = std::memory_order_acq_rel);
    bool compare_exchange(T*& expected, T* desired);                  // a refusal changes nothing (GEN-26)

    T* operator->() const;
    T& operator*() const;                                             // GEN-27
    explicit operator bool() const noexcept;
};
// Rule (GEN-74) supplies:
//   - require_type<T>(), which can reject a target type at compile time;
//   - a check applied in the checked form when the pointer is written and when
//     it is followed, given the segment the pointer is in, the segment of its
//     target, and the target's offset and size. The unchecked form calls none.

// From an address to its segment (GEN-13, GEN-18)
template<class Table>
concept AddressTable = requires(const void* address) {
    { Table::segment_of(address) } -> std::same_as<const SegmentRecord*>;
};
```

The segment space, which gyldan-mapped and the heap segments here both meet:

```cpp
class SegmentView {            // this provider's admitted segment view, or unknown
public:
    static constexpr SegmentView unknown() noexcept;
    // What a space says of a segment it has (GEN-100).
    static constexpr SegmentView known(std::byte* base, base::ByteCount capacity,
                                       base::ByteOffset first_object, base::ByteOffset end,
                                       Sealing sealing, Tier tier) noexcept;
    constexpr bool is_known() const noexcept;
    constexpr base::ByteCount capacity() const noexcept;         // immutable logical creation size
    constexpr base::ByteOffset first_object() const noexcept;
    constexpr base::ByteOffset end() const noexcept;            // known seal extent: used_end; always within capacity
    constexpr Sealing sealing() const noexcept;                  // writable, sealed
    constexpr Tier tier() const noexcept;
    constexpr std::byte* address(base::ByteOffset) const noexcept;
};

template<class Space>
concept SegmentSpace = requires(const Space& space, SegmentNumber number) {
    { space.view(number) } -> std::same_as<SegmentView>;
};
// view(number) may attach/admit the requested segment and propagate provider errors.
// No noexcept requirement: direct pointer and fixed-reference access use this
// demand-attachment route without requiring an explicit preparation call.

template<class Space>
concept WritableSpace = SegmentSpace<Space> &&
    requires(Space& space, SegmentNumber number, base::ByteCount size,
             GenerationNumber sealed_by, base::ByteOffset used_end) {
        { space.create_segment(number, size) } -> std::same_as<SegmentView>;   // whole, at this size; GEN-101
        { space.seal_segment(number, sealed_by, used_end) } -> std::same_as<SegmentView>;   // GEN-91, GEN-94
    };
// create_segment throws SegmentRefused for a number that is taken and for a
// size no segment may have (GEN-101, GEN-102).
// seal_segment receives the original sealing generation and exact exclusive
// used-end offset from the segment's start; body length = used_end-first_object.
// The provider records both facts in its own seal representation (GEN-94).

class SegmentSize {            // the sizes a segment may have (GEN-102, GEN-103)
public:
    static constexpr base::ByteCount unit() noexcept;       // every size is a whole number of these
    static constexpr base::ByteCount smallest() noexcept;   // one unit
    static constexpr base::ByteCount largest() noexcept;    // 2^48 bytes
    static constexpr base::ByteCount standard() noexcept;   // the configured size when none is given (GEN-69)
    static constexpr bool allows(base::ByteCount) noexcept;
};

template<class Space>
concept DatabaseSpace = SegmentSpace<Space> && requires(const Space& space) {
    { space.publication() } -> std::same_as<const Publication&>;   // GEN-44, GEN-45
};

template<class T, SegmentSpace Space>
T* resolve(const Space&, SegmentNumber, base::ByteOffset);   // for code that has a space and no pointer

// Writes the first generation's descriptor (GEN-47) at a place the space
// supplies, and publishes it. A space calls it once, when it makes a database.
template<DatabaseSpace Space>
void publish_first_generation(Space&, SegmentPtr<GenerationDescriptor> place);
```

Allocation and generations:

```cpp
class AllocationMark {         // a segment and the first free offset in it
public:
    static constexpr AllocationMark start() noexcept;
    static constexpr AllocationMark at(SegmentNumber, base::ByteOffset next_free);   // GEN-112
    constexpr SegmentNumber segment() const noexcept;
    constexpr base::ByteOffset next_free() const noexcept;
    friend constexpr std::strong_ordering operator<=>(const AllocationMark&, const AllocationMark&) noexcept;
};

template<class T>
struct Allocation { SegmentPtr<T> pointer; T* address; };

class RootValues {             // every root slot of one generation, as one value (GEN-55)
public:
    SegmentPtr<std::byte> at(RootSlot) const noexcept;
    friend bool operator==(const RootValues&, const RootValues&) noexcept;
};

template<DatabaseSpace Space>
class Snapshot {               // a reader: one generation
public:
    static Snapshot latest(const Space&);                               // throws base::Damaged (GEN-54)
    static Snapshot of(const Space&, SegmentPtr<GenerationDescriptor>); // throws base::Damaged (GEN-54)
    GenerationNumber generation() const noexcept;
    SegmentPtr<GenerationDescriptor> descriptor() const noexcept;       // GEN-55
    SegmentPtr<GenerationDescriptor> previous() const noexcept;         // null for the first generation
    AllocationMark allocation_mark() const noexcept;
    const RootValues& roots() const noexcept;
    template<class T = std::byte> SegmentPtr<T> root(RootSlot) const noexcept;
};
```

The writer:

```cpp
template<class Lock>           // a held lock: taken when made, released when destroyed (GEN-60)
concept WriterExclusion = std::destructible<Lock>;

template<class Lock>           // a lock a writer can take itself, from whatever names it (GEN-69)
concept NamedExclusion = WriterExclusion<Lock> &&
    std::constructible_from<Lock, const typename Lock::name_type&>;

enum class WriterLocking { for_life, on_demand };
enum class WriterHolding { held, not_held };
enum class CommitState   { open, published, abandoned };

template<DatabaseSpace Space, WriterExclusion Lock>
class Writer {
public:
    // GEN-69. Takes the lock that `name` names: now if for_life, at each hold()
    // if on_demand. What the lock throws when another holds it is not caught.
    template<NamedExclusion Named = Lock>
    Writer(Space&, const typename Named::name_type& name,
           base::ByteCount segment_size = SegmentSize::standard(),
           WriterLocking = WriterLocking::for_life);
    // GEN-69. Writes under a lock the caller holds and keeps. The lock stays
    // held, and outlives the writer.
    Writer(Space&, const Lock& held,
           base::ByteCount segment_size = SegmentSize::standard());

    Snapshot<Space> latest() const;
    void hold();                                            // GEN-67
    void release();                                         // GEN-67
    WriterHolding holding() const noexcept;

    class Commit {
    public:
        CommitState state() const noexcept;                 // GEN-66
        const Snapshot<Space>& base() const noexcept;
        GenerationNumber generation() const noexcept;       // the number it will publish

        // Zero-filled space above the base's mark (GEN-30, GEN-31). Each
        // throws store::AllocationRefused (GEN-38).
        template<class T> Allocation<T> create();
        Allocation<std::byte> allocate(base::ByteCount size, base::Alignment alignment);

        AllocationMark mark() const noexcept;
        void rewind(AllocationMark to);                     // GEN-34, GEN-39

        template<class T = std::byte> SegmentPtr<T> root(RootSlot) const noexcept;   // the base's, until set (GEN-46)
        template<class T> void set_root(RootSlot, SegmentPtr<T>);

        GenerationNumber publish();                         // GEN-68; if it throws, the commit stays open
        template<std::invocable BeforeVisible>
        GenerationNumber publish(BeforeVisible&&);          // GEN-63
        void abandon();
    };

    Commit begin();                                         // GEN-67
};
```

The store this repository supplies to gyldan-store's definition (GEN-4):

```cpp
template<DatabaseSpace Space, WriterExclusion Lock, CheckPolicy Check = DefaultCheck>
struct GenerationStore {               // meets store::AllocationStore
    class transaction;                 // an open commit of Writer<Space, Lock>; number() is its generation's,
                                       // as a store::TransactionNumber
    class published;                   // a Snapshot<Space>; number() is its generation's, likewise
    template<class T> class fixed_ref;          // wraps SegmentPtr<T, Check> and takes the transaction (GEN-17)
    template<class T> class stored_fixed_ref;   // wraps StoredSegmentPtr<T, AnyTarget, Check>
    static constexpr store::Checking checking;  // checked exactly when Check is Checked
};
// fixed_ref throws store::AllocationRefused (GEN-38) in both forms and, in the
// checked form, store::InvalidReference with no_object and holder_not_own (GEN-17).
```

Heap segments and errors:

```cpp
class HeapSegments {           // meets WritableSpace and DatabaseSpace
public:
    HeapSegments();                     // no segments and nothing published: for allocation alone (GEN-85)
    static HeapSegments database();     // with its first generation published
    // The number in a segment's seal (GEN-81); empty for a segment that is not sealed.
    std::optional<GenerationNumber> sealed_by(SegmentNumber) const;
};

class HeapLock {               // the writer's lock in process memory (GEN-83); meets NamedExclusion
public:
    class Name {                        // what the lock is taken on: one for each part written independently
    public:
        Name();                         // a new lock that nobody holds; every copy names that same lock
    };
    using name_type = Name;
    explicit HeapLock(const Name&);     // takes it, or throws HeapLockRefused
    ~HeapLock();                        // releases it
};

enum class PointerFault {
    offset_zero, offset_too_large,                    // GEN-19
    address_in_no_segment,                            // GEN-25
    pointer_in_no_segment, target_in_no_segment, other_space,   // GEN-24
    null_dereference,                                 // GEN-27
    unknown_segment, inside_headers, past_committed_bytes, misaligned,
    beyond_generation, tier_violation,                // GEN-20
    published, sealed,                                // GEN-65, GEN-92
};
class InvalidPointer : public std::logic_error {
public:
    PointerFault fault() const noexcept;
};

enum class UsageFault {
    commit_not_open,                                  // GEN-66
    commit_already_open, lock_not_held, lock_already_held,
    lock_held_for_life, commit_still_open,            // GEN-67
    publication_moved,                                // GEN-68
    invalid_segment_size,                             // GEN-69
    rewind_outside_commit,                            // GEN-39
    mark_outside_objects,                             // GEN-112
    no_such_root_slot,                                // GEN-41
};
class InvalidUse : public std::logic_error {
public:
    UsageFault fault() const noexcept;
};

enum class SegmentRefusal { number_taken, invalid_size };   // GEN-101: the same on every segment space
class SegmentRefused : public std::runtime_error {
public:
    SegmentRefusal reason() const noexcept;
};

enum class HeapLockRefusal { held };                  // GEN-83
class HeapLockRefused : public std::runtime_error {
public:
    HeapLockRefusal reason() const noexcept;
};
```

A generation that cannot be taken (GEN-54) is reported with `Damaged` of
gyldan-base: `missing` for a null publication word, `invalid_value` for a
word or a pointer that names no segment the space has, and `unknown_kind`
for bytes that are not a descriptor. An allocation that is refused (GEN-38)
is reported with `AllocationRefused` of gyldan-store: `zero_size`,
`too_large`, `alignment_too_large`, and `no_room` when no segment number is
left.

## Tests required

- gyldan-store's conformance suite, on heap segments, in both forms of
  checking (GEN-4). In the checked form the fixed reference's two refusals
  carry gyldan-store's reasons (GEN-17).
- Pointers:
  - every fault of GEN-20 provoked and named;
  - every refusal of GEN-24 provoked and named, with the stored word
    unchanged after each (GEN-26), and the same after a refused
    compare-exchange;
  - a word that breaks the tier rule or the pointer's own rule, placed in
    memory some other way, refused when followed;
  - a runtime pointer made from a segment and an offset, with offset zero and
    an offset of 2^48 refused (GEN-19), and one made from an address outside
    every segment refused in both forms (GEN-25);
  - a null pointer dereferenced (GEN-27);
  - a null pointer ordered before every other, a pointer used as a key in an
    ordered and in an unordered container (GEN-110), and pointers converted
    and compared across types and forms (GEN-111);
  - a runtime pointer kept while its segment is taken away and given back at
    another address, on a test segment space that can do so (GEN-28);
  - a rule that refuses a target, and one that rejects a type at compile
    time (GEN-74);
  - the stored word's atomic behaviour; null in zero-filled memory.
- Allocation:
  - alignment of the offset and of the address, for alignments from 1 to
    4096 bytes (GEN-31);
  - rollover to the next segment;
  - the declared configured payload maximum accepted at every supported
    alignment, and one byte above it refused as `too_large` before any mark,
    extent, root or segment-creation change (GEN-37); the next valid allocation
    lands exactly where it would have without the refused call;
  - each refusal of GEN-38, by gyldan-store's named reason, in both forms
    of checking, with the mark unchanged;
  - rewinding, across a rollover too, with the same pointers given again and
    zero-filled (GEN-34), and each refusal of GEN-39;
  - reuse after an abandoned commit, including one that rolled over
    (GEN-95);
  - GEN-32 by running the same calls twice, and again after an abandoned
    commit that allocated differently.
- Sealing: after a publication every segment below the published mark's
  segment is sealed and no other; a commit that rolls over and is then
  rewound or abandoned seals nothing; a write into a sealed segment is
  refused by name (GEN-90 to GEN-95). Each seal holds the number of the
  generation whose publication made it, the same for every segment that one
  publication sealed, and the descriptor of every generation that a commit
  made before that one lies in a sealed segment (GEN-94, GEN-96).
  Capture each notification's original generation and exact used end, including
  metadata/alignment padding and retained historical allocations. Force a
  partial tail at rollover, then rewind or abandon farther speculative writes
  before a smaller successful commit; those discarded writes must not enlarge
  the seal. Repeat allocation replay and notification retry and compare the
  same extents. Heap and mapped retain full configured physical capacity while
  exposing the same known sealed body extent. The mapped owner verifies that
  sealed files keep their full length and shortened files are refused. No
  sealed object, historical allocation or physical tail is removed.
- Generations:
  - the contents of the first generation, and the number and previous
    descriptor of each later one (GEN-47);
  - a chain of commits;
  - roots carried forward, and a commit that sets nothing publishing the same
    roots under the next number with its descriptor as its only allocation
    (GEN-46, GEN-48);
  - a reader that holds an old generation while many more are published, and
    one taken again from its descriptor's pointer (GEN-55);
  - an abandoned commit invisible to all;
  - a damaged publication refused: zero-filled bytes, a null word, and a word
    that names no segment, both through the publication word and through a
    descriptor pointer given directly (GEN-54);
  - a root slot beyond the last refused (GEN-41).
- The writer:
  - a second writer refused, on heap segments with the lock of GEN-83, and
    the lock free again when the first writer is destroyed;
  - the step of GEN-63 failing leaves nothing published and the commit open,
    and the commit then publishes;
  - each refusal of GEN-66, GEN-67 and GEN-69;
  - publishing refused when the publication word was moved (GEN-68);
  - a writer made from a lock the caller holds, with a lock type that cannot
    be made from a name; the lock is still held, and still the caller's,
    after the writer is destroyed (GEN-69);
  - the lock of GEN-83 refusing a second holder that reaches it through a
    copy of what names it, and two locks made apart not excluding each
    other.
- The segment space: a segment made at a size no segment may have, refused
  by name with the number still free afterwards; a segment then made at that
  number; and a second making of the same number refused by name (GEN-101).
- Segment sizes: the unit, the smallest, the largest and the default are
  allowed sizes; zero, a size that is not a whole number of units and a size
  above the largest are not (GEN-102, GEN-103).
- Tiers: a pointer into any other tier, higher or lower, refused when stored
  and when followed. A reader that holds a generation of each of two tiers
  sees neither change when the other tier commits, and the two tiers count
  their generations apart (GEN-70).
- A check that following an already admitted target in this provider allocates
  nothing and builds no diagnostic text (GEN-22). A demand-attachment test world records
  first-use resource work, then injects provider failure through direct
  runtime/stored pointer following and runtime/stored fixed-reference reads,
  in both checking forms. The original provider exception reaches the caller
  without termination, conversion to an unknown segment, or a new prewarm
  requirement. Also start with a physically mapped but unverified segment:
  required first-use validation runs before any body address is returned,
  provider checksum damage stays distinct from I/O failure, and subsequent
  admitted reads use the bounded path. This adds no eager whole-handle checksum
  pass. Mapped runs the same paths with real mapping I/O and integrity failures.
- The whole suite is run twice, once with each form of checking as the
  build's default (GEN-29).
- Every one of these runs on heap segments here and is run again on segment
  files by gyldan-mapped.

## Out of scope

- Files, mapping, and locks between processes:
  [gyldan-files](../../gyldan-files/dev-docs/REQUIREMENTS.md) and
  [gyldan-mapped](../../gyldan-mapped/dev-docs/REQUIREMENTS.md).
- Copied objects reached by an unchanging reference:
  [gyldan-object-table](../../gyldan-object-table/dev-docs/REQUIREMENTS.md),
  which is written over any store of gyldan-store's definition that offers
  fixed objects, this one among them.
- Making a change durable. GEN-63 gives the caller the moment to do it.
- Reclaiming space.
- Readers in other processes noticing that a database's files were replaced:
  gyldan-mapped.
- Whether segments can be trusted after a restart of the system, the record
  of the boot they were written in, and checking a sealed segment's contents
  against its seal: gyldan-mapped. Heap segments have none of these. They
  are gone with their process.
- What a tier's data about the tiers below it means (GEN-73). That belongs to
  whoever builds one tier on another.

## Deferred storage features

Automatic larger-segment allocation beyond GEN-37's configured payload maximum
and physical truncation of unused sealed tails are outside the first build.
Their varying-capacity reuse and mapping-lifetime questions are future work,
not first-build completion gates. Exact used extents under GEN-94 remain
required for seal checksums. Future scope is recorded in
[deferred storage features](../../dev-docs/DEFERRED_STORAGE_FEATURES.md).

## Open decisions

1. **How a tier names the tiers it is built on** (GEN-73). It is required
   that only plain data crosses a tier: a tier and a number. The options for
   that data:
   - this repository gives it a form and a place of its own: a place in the
     descriptor, and the way from a tier's identity to that tier's
     generations;
   - this repository leaves both to its user, as it leaves the root slots
     (GEN-42).

   Also undecided: whether, within a tier, a pointer may only point to
   earlier data.
2. **Varying segment capacity is deferred.** GEN-35/37 establish one fixed
   configured capacity per tier and refuse oversized allocations in the first
   build. Ordinary retained-file reuse is settled by GEN-30/34/95. No resize,
   replacement/removal or future variable-capacity protocol is needed to
   complete that behavior; see the deferred storage feature record above.
3. **Whether a segment space holds one tier or several.** Each tier has its
   own publication word, its own writer's lock and its own allocation mark
   (GEN-60, GEN-70). The options:
   - a segment space holds one tier. It has one publication word and one
     series of segment numbers, and a database with several tiers has a
     space for each. The interface as written assumes this: making a segment
     names no tier, and a space has one publication word. A pointer into
     another tier is then a pointer into another space;
   - one segment space holds several tiers under one series of segment
     numbers. Making a segment then names its tier, and a space gives a
     publication word for each tier. The rule that an allocation moves to
     the next segment number (GEN-30) then has to say which numbers a tier
     may take, so that GEN-32 still holds when two tiers are written at the
     same time.

   How one open of segment files holds several tiers, which gyldan-mapped
   has to decide, follows from this. Each part of a database that is written
   independently already has a root file of its own there, and so a
   publication word of its own (MAP-52 of gyldan-mapped, CAT-20 of
   gyldan-catalog).
4. **How a stored pointer finds its table when one process has segment spaces
   of more than one kind** (GEN-13, GEN-18). Heap segments and segment files
   each supply a table from an address to its segment. The pointer types
   name no table, and one process can hold a database of each kind. The
   options:
   - one table for the whole process, whose shape is stated here, into which
     every segment space enters its segments. Its memory is supplied from
     outside, because reserving address space is an operating-system call
     (GEN-1);
   - the table is a compile-time parameter of the pointer types. A pointer
     into heap segments and a pointer into segment files are then different
     types, and a store names the table of its own space.
