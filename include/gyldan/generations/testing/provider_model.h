#pragma once
#include <thread>
#include <gyldan/generations/testing/model.h>

namespace gyldan::generations::testing {
// Provider-independent versions of the pointer/allocator/publication checks.
// Native worlds prepare capacity before returning their store.
template <class World> class ProviderModel : public ::testing::Test {};

TYPED_TEST_SUITE_P(ProviderModel);

TYPED_TEST_P(ProviderModel, CanonicalPointerAtomicsAndSpaceIdentity) {
    using S = typename TypeParam::store;
    using Space = typename S::space_type;
    constexpr auto check = S::pointer_policy::value;
    using Pointer = SegmentPtr<ModelWord, Space, check>;
    using Stored = StoredSegmentPtr<ModelWord, Space, AnyTarget, check>;
    auto store = TypeParam::make_store();
    auto &space = store->space();
    BumpAllocator<Space, check> allocator(space, AllocationMark::start(),
                                          Space::capacity(space.context_handle()));
    auto value = allocator.template create<ModelWord>();
    value.address->value = std::uint64_t{71};
    auto field = allocator.template create<Stored>();
    field.address->store(value.pointer);
    EXPECT_EQ(field.address->load()->value.value(), 71U);
    EXPECT_EQ(Pointer::from_address(value.address), value.pointer);
    auto expected = Pointer::null();
    EXPECT_FALSE(field.address->compare_exchange(expected, Pointer::null()));
    EXPECT_EQ(expected, value.pointer);
    EXPECT_TRUE(field.address->compare_exchange(expected, Pointer::null()));
    EXPECT_EQ(field.address->exchange(value.pointer), Pointer::null());
    std::array<std::uint8_t, 8> bytes{};
    std::memcpy(bytes.data(), field.address, bytes.size());
    EXPECT_EQ(bytes[0], 0);
    EXPECT_EQ(bytes[1], 1);
    auto other = TypeParam::make_store();
    auto alien = Pointer::at(other->space(), value.pointer.segment(), value.pointer.offset());
    EXPECT_NE(alien, value.pointer);
}

TYPED_TEST_P(ProviderModel, MaximumAlignmentRewindAndDeterministicReuse) {
    using S = typename TypeParam::store;
    using Space = typename S::space_type;
    auto store = TypeParam::make_store();
    auto &space = store->space();
    BumpAllocator<Space> allocator(space, AllocationMark::start(),
                                   Space::capacity(space.context_handle()));
    const auto initial = allocator.mark();
    const auto maximum = allocator.largest_allocation();
    EXPECT_THROW(allocator.allocate(maximum + base::ByteCount::bytes(1), base::Alignment::word()),
                 store::AllocationRefused);
    EXPECT_EQ(allocator.mark(), initial);
    auto first = allocator.allocate(maximum, base::Alignment::bytes(4096));
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(first.address) % 4096, 0U);
    auto second = allocator.allocate(maximum, base::Alignment::word());
    EXPECT_EQ(second.pointer.segment(), first.pointer.segment().next());
    allocator.rewind(initial);
    EXPECT_EQ(allocator.allocate(maximum, base::Alignment::bytes(4096)).pointer, first.pointer);
    EXPECT_EQ(allocator.allocate(maximum, base::Alignment::word()).pointer, second.pointer);
}

TYPED_TEST_P(ProviderModel, PublicationHookFailureRetainsOneFrozenCandidate) {
    using S = typename TypeParam::store;
    using Ref = typename S::template fixed_ref<ModelWord>;
    auto store = TypeParam::make_store();
    auto old = TypeParam::latest(*store);
    auto tx = TypeParam::begin(*store);
    auto value = Ref::create(tx);
    tx.set_root(RootSlot::at(0), value.ref);
    std::atomic<bool> refuse{true};
    EXPECT_THROW(store->publish(std::move(tx),
                                [&] {
                                    if (refuse.load()) {
                                        throw std::runtime_error("hook refused");
                                    }
                                }),
                 std::runtime_error);
    const auto mark = tx.mark();
    EXPECT_EQ(TypeParam::latest(*store).snapshot().generation(), old.snapshot().generation());
    auto published = TypeParam::publish(*store, std::move(tx));
    EXPECT_EQ(published.snapshot().allocation_mark(), mark);
    EXPECT_EQ(published.snapshot().generation(), old.snapshot().generation().next());
}

TYPED_TEST_P(ProviderModel, SnapshotPinAndConcurrentWholePublications) {
    using S = typename TypeParam::store;
    using Ref = typename S::template fixed_ref<ModelWord>;
    auto store = TypeParam::make_store();
    std::atomic<bool> done{false}, valid{true};
    std::thread reader([&] {
        while (!done.load(std::memory_order_acquire)) {
            auto current = TypeParam::latest(*store);
            auto root = store->root(current, RootSlot::at(0)).template as<ModelWord>();
            if (!root.is_null() && root.read(current)->value.value() !=
                                       base::NumberAccess::raw(current.snapshot().generation())) {
                valid = false;
            }
        }
    });
    for (unsigned i = 0; i < 20; ++i) {
        auto tx = TypeParam::begin(*store);
        const auto generation = TypeParam::latest(*store).snapshot().generation().next();
        auto value = Ref::create(
            tx, [&](auto &object) { object.value = base::NumberAccess::raw(generation); });
        tx.set_root(RootSlot::at(0), value.ref);
        static_cast<void>(TypeParam::publish(*store, std::move(tx)));
    }
    done.store(true, std::memory_order_release);
    reader.join();
    EXPECT_TRUE(valid.load());
    auto snapshot = TypeParam::latest(*store).snapshot();
    const auto number = snapshot.generation();
    store.reset();
    EXPECT_EQ(snapshot.generation(), number);
    EXPECT_EQ(snapshot.template root<ModelWord>(RootSlot::at(0))->value.value(),
              base::NumberAccess::raw(number));
}

REGISTER_TYPED_TEST_SUITE_P(ProviderModel, CanonicalPointerAtomicsAndSpaceIdentity,
                            MaximumAlignmentRewindAndDeterministicReuse,
                            PublicationHookFailureRetainsOneFrozenCandidate,
                            SnapshotPinAndConcurrentWholePublications);
} // namespace gyldan::generations::testing
