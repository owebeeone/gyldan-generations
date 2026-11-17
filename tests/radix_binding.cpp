#include <gtest/gtest.h>
#include <gyldan/generations/generations.h>
#include <gyldan/radix_map/radix_map.h>

namespace g = gyldan::generations;
namespace b = gyldan::base;

class ObjectKey : public b::TypedNumber<ObjectKey, std::uint64_t> {
  public:
    static constexpr ObjectKey at(std::uint64_t value) noexcept {
        return ObjectKey(value);
    }

  private:
    friend struct b::NumberAccess;

    constexpr explicit ObjectKey(std::uint64_t value) noexcept : TypedNumber(value) {}

    static constexpr ObjectKey from_representation(std::uint64_t value) noexcept {
        return at(value);
    }
};

template <class S> void verify_radix_binding() {
    using Payload = b::Fixed<b::WireU64>;
    using Ref = typename S::template fixed_ref<Payload>;
    using Map = gyldan::radix_map::RadixMap<S, ObjectKey, Ref>;
    S store(g::SegmentSize::smallest());
    auto tx = store.begin();
    auto root = Map::empty();
    std::vector<Ref> original;
    for (std::uint64_t value = 0; value < 160; ++value) {
        auto payload = Ref::create(tx, [&](Payload &object) { object = value; });
        original.push_back(payload.ref);
        root = Map::set(tx, root, ObjectKey::at(value), payload.ref);
    }
    auto before = store.publish(std::move(tx));
    auto writer = store.begin();
    auto replacement = Ref::copy(writer, *original[77].read(before));
    replacement.object.with_object([](Payload &object) { object = std::uint64_t{777}; });
    auto changed = Map::set(writer, root, ObjectKey::at(77), replacement.ref);
    auto after = store.publish(std::move(writer));
    for (std::uint64_t value = 0; value < original.size(); ++value) {
        auto old = Map::find(before, root, ObjectKey::at(value));
        auto current = Map::find(after, changed, ObjectKey::at(value));
        ASSERT_TRUE(old.has_value());
        ASSERT_TRUE(current.has_value());
        EXPECT_EQ(old->read(before)->value(), value);
        EXPECT_EQ(current->read(after)->value(), value == 77 ? 777 : value);
    }
    auto removing = store.begin();
    auto removed = Map::remove(removing, changed, ObjectKey::at(77));
    auto last = store.publish(std::move(removing));
    EXPECT_FALSE(Map::find(last, removed.root, ObjectKey::at(77)).has_value());
    EXPECT_EQ(Map::find(after, changed, ObjectKey::at(77))->read(after)->value(), 777U);
}

TEST(Downstream, CheckedRadixOverGenerationStore) {
    verify_radix_binding<g::GenerationStore<g::HeapSegments, g::HeapLock, g::Checking::checked>>();
}

TEST(Downstream, UncheckedRadixOverGenerationStore) {
    verify_radix_binding<g::UncheckedHeapStore>();
}
