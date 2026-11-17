# Snapshot checkpoint and provider origins

17 November 2026. Metadata support for Mapped/Shared's required sealed restart
and repair protocols. This API alone does not implement prefix adoption,
private overlays, durable certificates or physical file repair.

## Snapshot value

`checkpoint.h` exposes a copyable, context-free `Checkpoint`:

```cpp
static constexpr base::ByteCount encoded_size() noexcept; // 192
static Checkpoint decode(base::ByteView);
std::array<std::uint8_t, 192> encode() const noexcept;
PublicationAddress address() const noexcept;
GenerationNumber generation() const noexcept;
AllocationMark allocation_mark() const noexcept;
```

`snapshot.checkpoint() noexcept` captures cached metadata without reading its
original descriptor. `Snapshot<Space, Check>::from_checkpoint(space, checkpoint)`
binds it to a new context, validates configured capacity and returns a cached
snapshot without provider admission or reading the old descriptor. Referenced
data still requires ordinary provider first-use integrity checks. CRC validates
bytes; the caller must validate certificate ownership and the durable journal
relationship before binding.

The wire envelope contains an eight-byte signature/version, eight-byte opaque
canonical descriptor address, 168-byte canonical descriptor, CRC-32C over the
first 184 bytes and four reserved zero bytes. Decode checks framing, kind, CRC,
reserved fields, generation, allocation mark, descriptor/previous/root bounds
and previous-descriptor ordering. Providers never parse private descriptor or
pointer words. Capacity is checked against the selected space when binding.

## Explicit resume

`Writer::begin_from(const Checkpoint&)` and
`GenerationStore::begin_from(const Checkpoint&)` start from a validated cached
base under normal writer exclusion. The provider's private publication must
already name that checkpoint's original descriptor address; a stale/moved base
is refused. These operations neither select a root nor authorize journal replay.
Recovery supplies a validated private context and retains original coordinates.

After the alpha checkpoint, `GenerationStore::published_from_checkpoint` binds
the same validated cached metadata into this store's public `published` view.
It preserves the store owner and original checkpoint coordinates without
reading or admitting the live/original descriptor. Referenced object bodies
still require ordinary provider admission; the factory does not authorize
arbitrary certificate or journal input.

## Optional provider contract

`CheckpointProvider<Space>` requires `DatabaseSpace` and these operations:

```cpp
void Space::begin_generation(context*, const Checkpoint& previous);
void Space::prepare_checkpoint(context*, const Checkpoint& previous,
                               const Checkpoint& candidate,
                               std::span<const UsedExtent> all_retained);
void Space::publication_succeeded(context*) noexcept;
void Space::abandon_publication(context*) noexcept;
```

`begin_generation` runs after writer entry/base validation and before caller
allocation. `prepare_checkpoint` runs after the candidate descriptor and return
snapshot freeze, before head/protection preparation and the journal hook. Its
borrowed span includes **all** retained extents, including the unsealed frontier.
A provider retaining it copies it during this fallible preparation. Retry sees
the same frozen candidate/extents. Providers without checkpoint preparation
allocate no additional extent buffer.

Origins stay private until successful publication. Only the nonthrowing dispatch
may attach already-prepared values to seal jobs. A segment's opened origin must
be its first *published* allocation, never an aborted/tentative allocation.
`abandon_publication` discards pending state on explicit/RAII abandonment and
when the writer dies while an open commit outlives it. The latter also preserves
Mapped's quarantine after native protection preparation.

Mapped owns identity/incarnation, opaque journal anchors, certificates and Files
durability. Shared validates journal boundaries and drives replay. Generations
gains no OS, Journal or Engine dependency.

## Validation

Run `20261117-164220-exehaqol`, source `e690664db49e`, passed **103 checks per
Debug/Release build on all six non-Pi profiles**: Windows 10/11, WSL GCC/Clang,
native ARM Mac and Rosetta x86-64 Mac. Pi passed the same 103 checks in both
modes in run `20261117-165311-0tbeti0i`, with the same source and one build job.
Tests cover round trips,
every byte corruption, checksum-valid semantic damage, capacity, restoration
while provider reads fail, stale bases, frozen retry, final-frontier extents and
writer-destruction cleanup. Both checking defaults run.

## Checkpoint boundary

This checkpoint deliberately leaves the sealed-prefix certificate/overlay/repair
implementation unfinished. The alpha checkpoint did not contain the public
GenerationStore checkpoint-to-`published` factory; the later Shared integration
addition above is separate work and needs its own validation. Neither metadata
factory establishes sealed-prefix adoption or repair by itself.
