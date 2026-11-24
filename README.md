# gyldan-generations

Header-only C++23 generation snapshots, deterministic segment allocation and a
heap-backed `AllocationStore`. Production dependencies are gyldan-base and
gyldan-store. No file or operating-system operation is implemented here.

The heap binding keeps `sealing_supported == false`. The native
[gyldan-mapped provider](../gyldan-mapped/README.md) now supplies external
publication, prepared capacity, exact-extent seal dispatch and native protection.
Shared provider suites run on both bindings; mapped records its native matrix.
Engine/Shared journal and recovery composition remains separate work.
See [API](dev-docs/API.md), the [phased plan](dev-docs/IMPLEMENTATION_PLAN.md)
and [requirements](dev-docs/REQUIREMENTS.md).
Executed checks are recorded in [validation](dev-docs/VALIDATION.md), with the
heap-only [lifetime argument](dev-docs/HEAP_LIFETIME_ARGUMENT.md).

```cpp
#include <gyldan/generations/generations.h>
namespace g = gyldan::generations;
using Word = gyldan::base::Fixed<gyldan::base::WireU64>;
g::HeapStore store;
auto writer = store.begin();
auto made = g::HeapStore::fixed_ref<Word>::create(writer, [](Word& value) {
    value = std::uint64_t{42};
});
writer.set_root(g::RootSlot::at(0), made.ref); // the caller owns this slot's meaning
auto snapshot = store.publish(std::move(writer));
auto root = store.root(snapshot, g::RootSlot::at(0)).as<Word>();
// root.read(snapshot)->value() == 42
```

Readers retain their generation through later publications. Allocation and
abandonment reuse deterministic coordinates; rewind restores exact used ends.
Segments have fixed capacity and rollover does not seal earlier owned objects.
Runtime pointers borrow the space; low-level snapshots privately pin its heap
storage. Store-facade views also require the store facade to remain alive.

```cmake
find_package(gyldan-generations CONFIG REQUIRED)
target_link_libraries(client PRIVATE gyldan::generations)
```

Workspace development and parallel validation:

```console
cmake --preset debug -DGYLDAN_DEPENDENCY_ROOT=..
cmake --build --preset debug
ctest --preset debug
gyldan-gci --repo gyldan-generations --dependency gyldan-base=gyldan-base --dependency gyldan-store=gyldan-store --dependency gyldan-testing=gyldan-testing --dependency gyldan-radix-map=gyldan-radix-map --platforms rpi,win11-x64-ntfs,win10-x64-ntfs,macos-arm,macos-x86,wsl-gcc,wsl-clang --parallel
```

Radix-map is optional test-only downstream integration. Self tests use
gyldan-testing and GoogleTest. The exported `testing/model.h` suite needs only
generations/base/store and GoogleTest. The default policy is gyldan-store's
`store::default_check` (checked). Both checking defaults run through
build-selected include paths, with both explicit policies exercised side by
side: `generation_unchecked_default` runs the suite with the unchecked default.
There are no C++ preprocessor branches. The `release-unchecked` preset sets
`GYLDAN_TEST_UNCHECKED`, which builds every test target with the unchecked
default and omits the then-identical `generation_unchecked_default`; see the
gyldan-store README.

The implementation adapts the MacBook probe's bump allocation, descriptors,
snapshots and writer lifecycle, using the older pointer code as a reference
for canonical atomics and address-based routing. Scratch was not mirrored.
