#pragma once
#include <gtest/gtest.h>
#include <gyldan/generations/store.h>

namespace gyldan::generations::testing {
struct ModelWord {
    base::Fixed<base::WireU64> value{};
};

template <class World> class GenerationModel : public ::testing::Test {
    static_assert(store::StoreWorld<World>);
};

TYPED_TEST_SUITE_P(GenerationModel);

TYPED_TEST_P(GenerationModel, RetainedSnapshotsAndRollback) {
    using W = TypeParam;
    using S = typename W::store;
    using Ref = typename S::template fixed_ref<ModelWord>;
    auto store = W::make_store();
    auto tx = W::begin(*store);
    auto first = Ref::create(tx, [](auto &object) { object.value = std::uint64_t{17}; });
    auto old = W::publish(*store, std::move(tx));
    for (std::uint64_t value = 0; value < 12; ++value) {
        auto writer = W::begin(*store);
        auto next = Ref::copy(writer, *first.ref.read(old));
        next.object.with_object([&](auto &object) { object.value = value; });
        if (value % 3 == 0) {
            W::abandon(*store, std::move(writer));
        } else {
            auto after = W::publish(*store, std::move(writer));
            EXPECT_EQ(next.ref.read(after)->value.value(), value);
        }
        EXPECT_EQ(first.ref.read(old)->value.value(), 17U);
        EXPECT_EQ(first.ref.read(W::latest(*store))->value.value(), 17U);
    }
}

TYPED_TEST_P(GenerationModel, RootCarryForwardAndEmptyCommit) {
    using W = TypeParam;
    using S = typename W::store;
    using Ref = typename S::template fixed_ref<ModelWord>;
    auto store = W::make_store();
    auto tx = W::begin(*store);
    auto value = Ref::create(tx, [](auto &object) { object.value = std::uint64_t{29}; });
    tx.set_root(RootSlot::at(4), value.ref);
    auto before = W::publish(*store, std::move(tx));
    auto empty = W::begin(*store);
    auto after = W::publish(*store, std::move(empty));
    EXPECT_EQ(after.snapshot().roots(), before.snapshot().roots());
    EXPECT_EQ(after.snapshot().previous(), before.snapshot().descriptor());
    auto root = store->root(after, RootSlot::at(4)).template as<ModelWord>();
    EXPECT_EQ(root.read(after)->value.value(), 29U);
}

TYPED_TEST_P(GenerationModel, StoredReferencesAndClone) {
    using W = TypeParam;
    using S = typename W::store;
    using Ref = typename S::template fixed_ref<ModelWord>;

    struct Holder {
        typename S::template stored_fixed_ref<ModelWord> child;
    };

    auto store = W::make_store();
    auto tx = W::begin(*store);
    auto value = Ref::create(tx);
    auto holder = S::template fixed_ref<Holder>::create(
        tx, [&](auto &object) { object.child.store(tx, value.ref); });
    auto before = W::publish(*store, std::move(tx));
    EXPECT_EQ(holder.ref.read(before)->child.load(before), value.ref);
    auto writer = W::begin(*store);
    auto copied = Ref::copy(writer, *value.ref.read(before));
    copied.object.with_object([](auto &object) { object.value = std::uint64_t{81}; });
    auto after = W::publish(*store, std::move(writer));
    EXPECT_EQ(value.ref.read(before)->value.value(), 0U);
    EXPECT_EQ(copied.ref.read(after)->value.value(), 81U);
}

REGISTER_TYPED_TEST_SUITE_P(GenerationModel, RetainedSnapshotsAndRollback,
                            RootCarryForwardAndEmptyCommit, StoredReferencesAndClone);
} // namespace gyldan::generations::testing
