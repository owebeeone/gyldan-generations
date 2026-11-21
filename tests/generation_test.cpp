#include <array>
#include <cstring>
#include <map>
#include <thread>
#include <unordered_set>
#include <vector>
#include <gtest/gtest.h>
#include <gyldan/generations/generations.h>
#include <gyldan/generations/testing/model.h>
#include <gyldan/generations/testing/provider_model.h>
#include <gyldan/store/testing/allocation_conformance.h>
#include "allocation_probe.h"

namespace g = gyldan::generations;
namespace b = gyldan::base;
namespace s = gyldan::store;
using Word = b::Fixed<b::WireU64>;
using Checked = g::GenerationStore<g::HeapSegments, g::HeapLock, g::Checking::checked>;
using Unchecked = g::UncheckedHeapStore;
using Worlds = ::testing::Types<s::BasicWorld<Checked>, s::BasicWorld<Unchecked>>;

namespace gyldan::store::testing {
INSTANTIATE_TYPED_TEST_SUITE_P(Heap, AllocationConformance, Worlds);
}

namespace gyldan::generations::testing {
INSTANTIATE_TYPED_TEST_SUITE_P(Heap, GenerationModel, Worlds);
}

namespace gyldan::generations::testing {
INSTANTIATE_TYPED_TEST_SUITE_P(Heap, ProviderModel, Worlds);
}

template <class Call> auto pointer_fault(Call &&call) {
    std::optional<g::PointerFault> result;
    try {
        call();
    } catch (const g::InvalidPointer &error) {
        result = error.fault();
    }
    return result;
}

template <class Call> auto reference_fault(Call &&call) {
    std::optional<s::ReferenceFault> result;
    try {
        call();
    } catch (const s::InvalidReference &error) {
        result = error.fault();
    }
    return result;
}

struct Tagged {
    static constexpr auto store_type = s::ObjectType::named("tagged");
    Word value{};
};

struct Different {
    static constexpr auto store_type = s::ObjectType::named("other");
    Word value{};
};

struct Larger {
    static constexpr auto store_type = Tagged::store_type;
    Word first{}, second{};
};

template <class S> struct Link {
    Word value{};
    typename S::template stored_fixed_ref<Link> next;
};

namespace gyldan::store {
template <class S>
struct ObjectLayout<Link<S>, S> : MemberLayout<Link<S>, S, &Link<S>::value, &Link<S>::next> {};
} // namespace gyldan::store

TEST(Pointer, CanonicalAtomicsIdentityAndSpaces) {
    auto space = g::HeapSegments::database(g::SegmentSize::smallest());
    g::BumpAllocator<g::HeapSegments, g::Checking::checked> allocator(
        space, g::AllocationMark::start(), g::SegmentSize::smallest());
    using Pointer = g::SegmentPtr<Word, g::HeapSegments, g::Checking::checked>;
    using Stored = g::StoredSegmentPtr<Word, g::HeapSegments, g::AnyTarget, g::Checking::checked>;
    auto target = allocator.create<Word>();
    *target.address = std::uint64_t{71};
    auto holder = allocator.create<Stored>();
    holder.address->store(target.pointer);
    EXPECT_EQ(holder.address->load()->value(), 71U);
    std::array<std::byte, 8> bytes;
    std::memcpy(bytes.data(), holder.address, bytes.size());
    EXPECT_EQ(bytes[0], std::byte{0});
    EXPECT_EQ(bytes[1], std::byte{1});
    EXPECT_EQ(Pointer::from_address(target.address), target.pointer);
    auto expected = Pointer::null();
    EXPECT_FALSE(holder.address->compare_exchange(expected, Pointer::null()));
    EXPECT_EQ(expected, target.pointer);
    EXPECT_TRUE(holder.address->compare_exchange(expected, Pointer::null()));
    EXPECT_EQ(holder.address->exchange(target.pointer), Pointer::null());
    EXPECT_EQ(holder.address->locate(), target.pointer);
    g::SegmentPtr<const Word, g::HeapSegments, g::Checking::unchecked> converted = target.pointer;
    EXPECT_EQ(converted, target.pointer);
    std::unordered_set<Pointer> values{target.pointer};
    EXPECT_TRUE(values.contains(converted.template as<Word>()));
    auto other = g::HeapSegments::database(g::SegmentSize::smallest());
    auto alien = Pointer::at(other, target.pointer.segment(), target.pointer.offset());
    EXPECT_NE(alien, target.pointer);
    EXPECT_EQ(pointer_fault([&] { holder.address->store(alien); }), g::PointerFault::other_space);
    EXPECT_EQ(holder.address->locate(), target.pointer);
    EXPECT_LT(Pointer::null(), target.pointer);
    EXPECT_EQ(pointer_fault(
                  [&] { Pointer::at(space, g::SegmentNumber::first(), b::ByteOffset::zero()); }),
              g::PointerFault::offset_zero);
    EXPECT_EQ(pointer_fault([&] {
                  Pointer::at(space, g::SegmentNumber::first(),
                              b::ByteOffset::at(std::uint64_t{1} << 48));
              }),
              g::PointerFault::offset_too_large);
    EXPECT_EQ(pointer_fault([&] { Pointer::from_address(reinterpret_cast<Word *>(&bytes)); }),
              g::PointerFault::address_in_no_segment);
    EXPECT_EQ(pointer_fault([&] { static_cast<void>(*Pointer::null()); }),
              g::PointerFault::null_dereference);
    EXPECT_EQ(pointer_fault([&] {
                  Pointer::at(space, g::SegmentNumber::first(), b::ByteOffset::at(8)).get();
              }),
              g::PointerFault::inside_headers);
    EXPECT_EQ(pointer_fault([&] {
                  Pointer::at(space, g::SegmentNumber::at(15), b::ByteOffset::at(8192)).get();
              }),
              g::PointerFault::unknown_segment);
}

TEST(Allocation, UniformMaximumRefusalsAndReplay) {
    const auto size = g::SegmentSize::smallest();
    for (std::uint64_t alignment = 1; alignment <= 4096; alignment *= 2) {
        g::HeapSegments space(size);
        g::BumpAllocator<g::HeapSegments> alloc(space, g::AllocationMark::start(), size);
        const auto initial = alloc.mark();
        EXPECT_THROW(alloc.allocate(
                         b::ByteCount::bytes(b::NumberAccess::raw(alloc.largest_allocation()) + 1),
                         b::Alignment::bytes(alignment)),
                     s::AllocationRefused);
        EXPECT_EQ(alloc.mark(), initial);
        EXPECT_FALSE(space.view(g::SegmentNumber::first()).is_known());
        auto bytes = alloc.allocate(alloc.largest_allocation(), b::Alignment::bytes(alignment));
        EXPECT_EQ(reinterpret_cast<std::uintptr_t>(bytes.address) % alignment, 0U);
        EXPECT_EQ(b::NumberAccess::raw(bytes.pointer.offset()) % alignment, 0U);
        const auto old = alloc.mark();
        alloc.allocate(b::ByteCount::bytes(24000), b::Alignment::word());
        EXPECT_GT(alloc.mark().segment(), old.segment());
        alloc.rewind(initial);
        auto again = alloc.allocate(alloc.largest_allocation(), b::Alignment::bytes(alignment));
        EXPECT_EQ(again.pointer, bytes.pointer);
        EXPECT_EQ(alloc.mark(), old);
        EXPECT_EQ(alloc.used_ends().size(), 1U);
        EXPECT_EQ(again.address[0], std::byte{});
        EXPECT_EQ(again.address[b::NumberAccess::raw(alloc.largest_allocation()) - 1], std::byte{});
        EXPECT_THROW(
            alloc.rewind(g::AllocationMark::at(g::SegmentNumber::first(), b::ByteOffset::at(4095))),
            g::InvalidUse);
    }
}

TEST(Generation, RootsSnapshotsPublicationFailureAndLifetime) {
    Checked store(g::SegmentSize::smallest());
    auto empty = store.latest();
    auto tx = store.begin();
    auto value = Checked::fixed_ref<Tagged>::create(
        tx, [](auto &object) { object.value = std::uint64_t{19}; });
    tx.set_root(g::RootSlot::at(3), value.ref);
    auto lease = value.object;
    auto before = tx.mark();
    EXPECT_THROW(store.publish(std::move(tx),
                               [] {
                                   const volatile bool refuse = true;
                                   if (refuse) {
                                       throw std::runtime_error("hook");
                                   }
                               }),
                 std::runtime_error);
    EXPECT_EQ(store.latest().number(), empty.number());
    const auto frozen = tx.mark();
    EXPECT_GT(frozen, before);
    auto after = store.publish(std::move(tx));
    EXPECT_EQ(tx.mark(), frozen);
    EXPECT_EQ(value.ref.read(after)->value.value(), 19U);
    EXPECT_EQ(reference_fault([&] { value.ref.read(empty); }), s::ReferenceFault::no_object);
    EXPECT_EQ(reference_fault([&] { lease.with_object([](auto &) {}); }),
              s::ReferenceFault::used_after_transaction);
    auto root = store.root(after, g::RootSlot::at(3)).template as<Tagged>();
    EXPECT_EQ(root, value.ref);
    auto writer = store.begin();
    EXPECT_EQ(reference_fault([&] { value.ref.write(writer); }), s::ReferenceFault::holder_not_own);
    EXPECT_EQ(reference_fault([&] { value.ref.template as<Different>().read(after); }),
              s::ReferenceFault::other_type);
    EXPECT_EQ(reference_fault([&] { value.ref.template as<Larger>().read(after); }),
              s::ReferenceFault::other_size);
    auto copy = Checked::fixed_ref<Tagged>::copy(writer, *value.ref.read(after));
    copy.object.with_object([](auto &object) { object.value = std::uint64_t{27}; });
    auto newer = store.publish(std::move(writer));
    EXPECT_EQ(value.ref.read(after)->value.value(), 19U);
    EXPECT_EQ(copy.ref.read(newer)->value.value(), 27U);
    auto held = g::Snapshot<g::HeapSegments, g::Checking::checked>::of(
        store.space(), after.snapshot().descriptor());
    EXPECT_EQ(held.roots(), after.snapshot().roots());
}

TEST(Store, SelfReferencesCloneAndRollback) {
    using Node = Link<Checked>;
    Checked store(g::SegmentSize::smallest());
    auto tx = store.begin();
    auto first = Checked::fixed_ref<Node>::create(tx);
    auto second = Checked::fixed_ref<Node>::create(tx);
    first.object.with_object([&](auto &object) { object.next.store(tx, second.ref); });
    auto copied = Checked::fixed_ref<Node>::copy(tx, *first.ref.read(tx));
    EXPECT_EQ(copied.ref.read(tx)->next.load(tx), second.ref);
    auto publication = store.publish(std::move(tx));
    auto writer = store.begin();
    const auto mark = writer.mark();
    auto discard = Checked::fixed_ref<Tagged>::create(writer);
    writer.rewind(mark);
    EXPECT_EQ(reference_fault([&] { discard.ref.read(writer); }), s::ReferenceFault::no_object);
    EXPECT_EQ(reference_fault([&] { discard.object.with_object([](auto &) {}); }),
              s::ReferenceFault::used_after_transaction);
    store.abandon(std::move(writer));
    EXPECT_EQ(first.ref.read(publication)->next.load(publication), second.ref);
    EXPECT_EQ(first.ref.read(publication)->next.read(publication), second.ref.read(publication));
}

TEST(Store, SuccessfulReadsAllocateNothing) {
    Checked store;
    auto tx = store.begin();
    auto value = Checked::fixed_ref<Tagged>::create(tx);
    auto view = store.publish(std::move(tx));
    begin_allocation_probe();
    const Tagged *found = nullptr;
    for (int attempt = 0; attempt < 1000; ++attempt) {
        found = value.ref.read(view);
    }
    auto count = end_allocation_probe();
    EXPECT_NE(found, nullptr);
    EXPECT_EQ(b::NumberAccess::raw(count), 0U);
}

struct ProviderFailure {};

class FaultSpace : public g::HeapSegments {
    explicit FaultSpace(g::HeapSegments base) : HeapSegments(std::move(base)) {}

  public:
    inline static bool refuse_view = false;
    inline static bool refuse_prepare = false;
    inline static bool refuse_create = false;
    using HeapSegments::HeapSegments;

    static FaultSpace database(g::SegmentSize size = g::SegmentSize::standard()) {
        return FaultSpace(g::HeapSegments::database(size));
    }

    static g::SegmentView view(context *handle, g::SegmentNumber number) {
        if (refuse_view) {
            throw ProviderFailure{};
        }
        return HeapSegments::view(handle, number);
    }

    static g::SegmentView create(context *handle, g::SegmentNumber number, g::SegmentSize size) {
        if (refuse_create) {
            throw ProviderFailure{};
        }
        return HeapSegments::create(handle, number, size);
    }

    static void prepare_publication(context *) {
        if (refuse_prepare) {
            throw ProviderFailure{};
        }
    }
};

TEST(Provider, BothPoliciesPropagateAdmissionFailureAndRetryPreparation) {
    using S = g::GenerationStore<FaultSpace>;
    S store(g::SegmentSize::smallest());
    auto tx = store.begin();
    const auto mark = tx.mark();
    FaultSpace::refuse_create = true;
    EXPECT_THROW(S::fixed_ref<Tagged>::create(tx), ProviderFailure);
    FaultSpace::refuse_create = false;
    EXPECT_EQ(tx.mark(), mark);
    auto made = S::fixed_ref<Tagged>::create(tx);
    FaultSpace::refuse_prepare = true;
    EXPECT_THROW(store.publish(std::move(tx)), ProviderFailure);
    FaultSpace::refuse_prepare = false;
    auto snapshot = store.publish(std::move(tx));
    auto checked = made.ref.location();
    g::SegmentPtr<Tagged, FaultSpace, g::Checking::unchecked> unchecked = checked;
    FaultSpace::refuse_view = true;
    EXPECT_THROW(checked.get(), ProviderFailure);
    EXPECT_THROW(unchecked.get(), ProviderFailure);
    EXPECT_THROW(made.ref.read(snapshot), ProviderFailure);
    FaultSpace::refuse_view = false;
    EXPECT_NE(made.ref.read(snapshot), nullptr);
}

TEST(Provider, PublicationReturnsPreparedViewWithoutPostHookAdmission) {
    using S = g::GenerationStore<FaultSpace>;
    S store(g::SegmentSize::smallest());
    auto tx = store.begin();
    const auto number = tx.number();
    auto made = S::fixed_ref<Tagged>::create(tx);
    const auto slot = g::RootSlot::at(3);
    tx.set_root(slot, made.ref);
    std::optional<S::published> result;
    unsigned calls = 0;
    EXPECT_NO_THROW(result.emplace(store.publish(std::move(tx), [&] {
        ++calls;
        FaultSpace::refuse_view = true;
    })));
    EXPECT_EQ(calls, 1U);
    EXPECT_THROW(store.latest(), ProviderFailure);
    FaultSpace::refuse_view = false;
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->number(), number);
    EXPECT_EQ(store.root(*result, slot), made.ref.template as<std::byte>());
    EXPECT_NE(made.ref.read(*result), nullptr);
}

TEST(Writer, LockModesBorrowedUnnameableLockAndMisuse) {
    auto space = g::HeapSegments::database(g::SegmentSize::smallest());
    g::HeapLock::Name name;
    auto copy = name;
    {
        g::HeapLock held(name);
        EXPECT_THROW(g::HeapLock duplicate(copy), g::HeapLockRefused);
        g::Writer writer(space, held, g::SegmentSize::smallest());
        auto tx = writer.begin();
        tx.publish();
    }
    g::Writer writer(space, name, g::SegmentSize::smallest(), g::WriterLocking::on_demand);
    EXPECT_THROW(writer.begin(), g::InvalidUse);
    writer.hold();
    EXPECT_THROW(writer.hold(), g::InvalidUse);
    auto tx = writer.begin();
    EXPECT_THROW(writer.release(), g::InvalidUse);
    EXPECT_THROW(writer.begin(), g::InvalidUse);
    tx.publish();
    EXPECT_THROW(tx.publish(), g::InvalidUse);
    EXPECT_THROW(tx.allocate(b::ByteCount::bytes(8), b::Alignment::word()), g::InvalidUse);
    writer.release();
    EXPECT_THROW(writer.release(), g::InvalidUse);

    struct Unnameable {
        Unnameable() = default;
    } borrowed;

    g::Writer<g::HeapSegments, Unnameable> other(space, borrowed, g::SegmentSize::smallest());
    auto open = other.begin();
    open.publish();
}

TEST(Generation, DamagedDescriptorsAndIndependentSpaces) {
    auto space = g::HeapSegments::database(g::SegmentSize::smallest());
    using Snap = g::Snapshot<g::HeapSegments>;
    auto good = Snap::latest(space);
    auto &publication = g::HeapSegments::publication(space.context_handle());
    publication.store(0, std::memory_order_release);
    EXPECT_THROW(Snap::latest(space), b::Damaged);
    publication.store(g::detail::wire(std::uint64_t{77} << 48), std::memory_order_release);
    EXPECT_THROW(Snap::latest(space), b::Damaged);
    publication.store(g::detail::wire(g::detail::PointerAccess::word(good.descriptor())),
                      std::memory_order_release);
    g::HeapLock::Name name;
    g::Writer writer(space, name, g::SegmentSize::smallest());
    auto tx = writer.begin();
    auto zeros = tx.allocate(b::ByteCount::of<g::GenerationDescriptor>(), b::Alignment::word());
    EXPECT_THROW(Snap::of(space, zeros.pointer.template as<g::GenerationDescriptor>()), b::Damaged);
    auto &bad = publication;
    bad.store(0, std::memory_order_release);
    EXPECT_THROW(tx.publish(), g::InvalidUse);
    bad.store(g::detail::wire(g::detail::PointerAccess::word(good.descriptor())),
              std::memory_order_release);
    tx.abandon();
    auto foreign = g::HeapSegments::database(g::SegmentSize::smallest());
    EXPECT_THROW(Snap::of(foreign, good.descriptor()), b::Damaged);
}

TEST(Allocation, RollbackUsedEndsRetainedSegmentsAndFreshZeroes) {
    Checked store(g::SegmentSize::smallest());
    auto writer = store.begin();
    using Bytes = Checked::fixed_ref<std::byte>;
    auto initial = writer.mark();
    auto first = Bytes::allocate(writer, b::ByteCount::bytes(45000), b::Alignment::word());
    auto partial = writer.mark();
    auto second = Bytes::allocate(writer, b::ByteCount::bytes(45000), b::Alignment::word());
    auto second_location = second.ref.location();
    auto physical_second = store.space().view(second_location.segment()).base();
    second.object.with_bytes([](auto bytes) {
        bytes.front() = std::byte{99};
        bytes.back() = std::byte{99};
    });
    EXPECT_EQ(writer.used_ends().at(first.ref.location().segment()), partial.next_free());
    writer.rewind(initial);
    EXPECT_EQ(writer.used_ends().size(), 1U);
    store.abandon(std::move(writer));
    auto retry = store.begin();
    auto same = Bytes::allocate(retry, b::ByteCount::bytes(45000), b::Alignment::word());
    auto same_second = Bytes::allocate(retry, b::ByteCount::bytes(45000), b::Alignment::word());
    EXPECT_EQ(same.ref.location(), first.ref.location());
    EXPECT_EQ(same_second.ref.location(), second_location);
    EXPECT_EQ(store.space().view(second_location.segment()).base(), physical_second);
    EXPECT_EQ(same_second.ref.read_bytes(retry).front(), std::byte{});
    EXPECT_EQ(same_second.ref.read_bytes(retry).back(), std::byte{});
    store.publish(std::move(retry));
}

TEST(Generation, SnapshotPinsSpaceAndReadersSeeWholePublishedRoots) {
    using Snap = g::Snapshot<g::HeapSegments>;
    auto snapshot = [] {
        auto space = g::HeapSegments::database(g::SegmentSize::smallest());
        return Snap::latest(space);
    }();
    EXPECT_EQ(snapshot.resolve(snapshot.descriptor())->number(), g::GenerationNumber::first());
    Checked store(g::SegmentSize::smallest());
    auto first = store.begin();
    auto initial = Checked::fixed_ref<Tagged>::create(
        first, [](auto &object) { object.value = std::uint64_t{1}; });
    first.set_root(g::RootSlot::at(0), initial.ref);
    store.publish(std::move(first));
    std::atomic<bool> finished{false};
    std::atomic<bool> correct{true};
    std::thread reader([&] {
        while (!finished.load(std::memory_order_acquire)) {
            auto view = store.latest();
            auto ref = store.root(view, g::RootSlot::at(0)).template as<Tagged>();
            if (ref.read(view)->value.value() == 0) {
                correct.store(false);
            }
        }
    });
    for (std::uint64_t value = 2; value < 70; ++value) {
        auto tx = store.begin();
        auto current =
            Checked::fixed_ref<Tagged>::create(tx, [&](auto &object) { object.value = value; });
        tx.set_root(g::RootSlot::at(0), current.ref);
        store.publish(std::move(tx));
    }
    finished.store(true, std::memory_order_release);
    reader.join();
    EXPECT_TRUE(correct.load());
}

TEST(Store, HolderOwnershipCrossSpaceAndPreparedFields) {
    Checked store(g::SegmentSize::smallest());
    Checked other(g::SegmentSize::smallest());
    auto tx = store.begin();
    auto foreign_tx = other.begin();
    auto holder = Checked::fixed_ref<Link<Checked>>::create(tx);
    auto target = Checked::fixed_ref<Link<Checked>>::create(tx);
    auto foreign = Checked::fixed_ref<Link<Checked>>::create(foreign_tx);
    auto prepare = holder.object.slot(&Link<Checked>::next).prepare(target.ref);
    std::move(prepare).install();
    EXPECT_EQ(holder.ref.read(tx)->next.load(tx), target.ref);
    EXPECT_EQ(reference_fault([&] {
                  holder.object.with_object(
                      [&](auto &object) { object.next.store(tx, foreign.ref); });
              }),
              s::ReferenceFault::wrong_transaction);
    auto snapshot = store.publish(std::move(tx));
    auto writer = store.begin();
    EXPECT_EQ(reference_fault([&] {
                  const_cast<Link<Checked> *>(holder.ref.read(snapshot))->next.clear(writer);
              }),
              s::ReferenceFault::holder_not_own);
    EXPECT_EQ(holder.ref.read(snapshot)->next.load(snapshot), target.ref);
    store.abandon(std::move(writer));
    other.abandon(std::move(foreign_tx));
}

TEST(Store, ScalarLeasesUseCallbacksWithoutMemberSlots) {
    s::PlainStore base;
    auto plain = base.begin();
    auto a = s::PlainStore::fixed_ref<int>::create(plain, [](int &value) { value = 4; });
    EXPECT_EQ(*a.ref.read(plain), 4);
    Checked store;
    auto tx = store.begin();
    auto value = Checked::fixed_ref<int>::create(tx, [](int &object) { object = 9; });
    value.object.with_object([](int &object) { object = 11; });
    EXPECT_EQ(*value.ref.read(tx), 11);
}

TEST(Generation, EmptyCommitOnlyAllocatesDescriptorAndCanonicalReplayMatches) {
    auto replay = [](bool speculate) {
        Checked store(g::SegmentSize::smallest());
        std::map<g::SegmentNumber, b::ByteOffset> retained;
        retained.emplace(g::SegmentNumber::control(),
                         b::ByteOffset::at(4096 + 64 + sizeof(g::GenerationDescriptor)));
        auto first = store.begin();
        auto start = first.mark();
        auto empty = store.publish(std::move(first));
        EXPECT_EQ(b::NumberAccess::raw(first.mark().next_free()) -
                      b::NumberAccess::raw(start.next_free()),
                  sizeof(g::GenerationDescriptor) + 64);
        EXPECT_EQ(empty.snapshot().previous().get()->number(), g::GenerationNumber::first());
        retained.insert_or_assign(first.mark().segment(), first.mark().next_free());
        for (std::uint64_t transaction = 0; transaction < 4; ++transaction) {
            if (speculate) {
                auto discarded = store.begin();
                for (int allocation = 0; allocation < 20; ++allocation) {
                    Checked::fixed_ref<std::byte>::allocate(discarded, b::ByteCount::bytes(12000),
                                                            b::Alignment::bytes(64));
                }
                store.abandon(std::move(discarded));
            }
            auto tx = store.begin();
            for (std::uint64_t value = 0; value < 6; ++value) {
                auto allocation = Checked::fixed_ref<std::byte>::allocate(
                    tx, b::ByteCount::bytes(4000), b::Alignment::bytes(64));
                allocation.object.with_bytes([&](auto bytes) {
                    bytes.front() = static_cast<std::byte>(value + transaction);
                });
            }
            store.publish(std::move(tx));
            for (auto [number, end] : tx.used_ends()) {
                retained.insert_or_assign(number, end);
            }
        }
        std::vector<std::byte> bytes;
        for (auto [segment, end] : retained) {
            auto view = store.space().view(segment);
            bytes.insert(bytes.end(), view.base(), view.base() + b::NumberAccess::raw(end));
        }
        return bytes;
    };
    EXPECT_EQ(replay(false), replay(true));
}

struct RefuseTarget {
    template <class T> static constexpr void require_type() {
        static_assert(!std::same_as<T, void>);
    }

    template <class Space>
    static void check(typename Space::context *, g::SegmentNumber, g::SegmentNumber, b::ByteOffset,
                      b::ByteCount) {
        const volatile bool refuse = true;
        if (refuse) {
            throw ProviderFailure{};
        }
    }
};

TEST(Pointer, RuleFailuresAndCompareExchangeLeaveWordUnchanged) {
    auto space = g::HeapSegments::database(g::SegmentSize::smallest());
    g::BumpAllocator<g::HeapSegments, g::Checking::checked> allocator(
        space, g::AllocationMark::start(), g::SegmentSize::smallest());
    using RulePointer =
        g::StoredSegmentPtr<Word, g::HeapSegments, RefuseTarget, g::Checking::checked>;
    auto holder = allocator.create<RulePointer>();
    auto target = allocator.create<Word>();
    EXPECT_THROW(holder.address->store(target.pointer), ProviderFailure);
    EXPECT_TRUE(holder.address->locate().is_null());
    auto expected = target.pointer;
    EXPECT_THROW(holder.address->compare_exchange(expected, target.pointer), ProviderFailure);
    EXPECT_TRUE(holder.address->locate().is_null());
    using Permissive =
        g::StoredSegmentPtr<Word, g::HeapSegments, RefuseTarget, g::Checking::unchecked>;
    auto unchecked = allocator.create<Permissive>();
    unchecked.address->store(target.pointer);
    EXPECT_EQ(unchecked.address->load(), target.address);
    RulePointer outside{};
    EXPECT_EQ(pointer_fault([&] { outside.locate(); }), g::PointerFault::pointer_in_no_segment);
}

TEST(Provider, SegmentSizesAndDuplicateCreation) {
    EXPECT_TRUE(g::SegmentSize::allows(g::SegmentSize::unit()));
    EXPECT_TRUE(g::SegmentSize::allows(g::SegmentSize::largest().bytes()));
    EXPECT_FALSE(g::SegmentSize::allows(b::ByteCount::zero()));
    EXPECT_FALSE(g::SegmentSize::allows(b::ByteCount::bytes(65537)));
    EXPECT_THROW(g::SegmentSize::of(b::ByteCount::zero()), g::InvalidUse);
    g::HeapSegments space(g::SegmentSize::smallest());
    EXPECT_THROW(g::HeapSegments::create(space.context_handle(), g::SegmentNumber::first(),
                                         g::SegmentSize::standard()),
                 g::SegmentRefused);
    EXPECT_FALSE(space.view(g::SegmentNumber::first()).is_known());
    g::HeapSegments::create(space.context_handle(), g::SegmentNumber::first(),
                            g::SegmentSize::smallest());
    EXPECT_THROW(g::HeapSegments::create(space.context_handle(), g::SegmentNumber::first(),
                                         g::SegmentSize::smallest()),
                 g::SegmentRefused);
    EXPECT_THROW(g::RootSlot::at(16), g::InvalidUse);
    EXPECT_EQ(g::RootSlot::every().size(), 16U);
    EXPECT_FALSE(Checked::sealing_supported);
    static_assert(!b::StoreObject<g::SegmentPtr<Word, g::HeapSegments>>);
    static_assert(!b::StoreObject<Checked::fixed_ref<Word>>);
}

TEST(Store, EarlierOwnedObjectRemainsWritableAfterRollover) {
    Checked store(g::SegmentSize::smallest());
    auto tx = store.begin();
    auto first = Checked::fixed_ref<Tagged>::create(tx);
    for (int index = 0; index < 2; ++index) {
        Checked::fixed_ref<std::byte>::allocate(tx, b::ByteCount::bytes(45000),
                                                b::Alignment::word());
    }
    EXPECT_GT(tx.mark().segment(), first.ref.location().segment());
    first.object.with_object([](auto &object) { object.value = std::uint64_t{92}; });
    first.ref.write(tx).with_object([](auto &object) { object.value = std::uint64_t{93}; });
    auto snapshot = store.publish(std::move(tx));
    EXPECT_EQ(first.ref.read(snapshot)->value.value(), 93U);
}

TEST(Generation, DescriptorHasCanonicalWordsAndOpaqueRoots) {
    Checked store(g::SegmentSize::smallest());
    auto initial = store.latest();
    const auto *bytes = reinterpret_cast<const std::byte *>(initial.snapshot().descriptor().get());
    EXPECT_EQ(bytes[0], std::byte{'g'});
    for (std::size_t index = 8; index < 15; ++index) {
        EXPECT_EQ(bytes[index], std::byte{});
    }
    EXPECT_EQ(bytes[15], std::byte{1});
    for (auto slot : g::RootSlot::every()) {
        EXPECT_TRUE(initial.snapshot().root(slot).is_null());
    }
    auto tx = store.begin();
    auto value = Checked::fixed_ref<Tagged>::create(tx);
    tx.set_root(g::RootSlot::at(7), value.ref);
    auto after = store.publish(std::move(tx));
    EXPECT_EQ(after.snapshot().root(g::RootSlot::at(7)),
              value.ref.location().template as<std::byte>());
}

struct Immovable {
    Word value;

    Immovable() noexcept : value{} {}

    Immovable(const Immovable &) = delete;
    Immovable(Immovable &&) = delete;
    Immovable &operator=(const Immovable &) = default;
    Immovable &operator=(Immovable &&) = delete;
};

TEST(Store, NonImplicitLifetimeCopyStartsTargetObject) {
    static_assert(b::StoreObject<Immovable> && std::is_trivially_copyable_v<Immovable>);
    Checked store;
    auto tx = store.begin();
    auto first = Checked::fixed_ref<Immovable>::create(
        tx, [](auto &object) { object.value = std::uint64_t{103}; });
    auto copied = Checked::fixed_ref<Immovable>::copy(tx, *first.ref.read(tx));
    EXPECT_NE(first.ref.read(tx), copied.ref.read(tx));
    EXPECT_EQ(copied.ref.read(tx)->value.value(), 103U);
}


TEST(Store, CheckedNumberTracksFrozenRetryPublicationAndAbandonment) {
    Checked store(g::SegmentSize::smallest());
    const auto before = store.latest().number();
    auto writer = store.begin();
    const auto candidate = writer.number();
    EXPECT_EQ(candidate, before.next());
    EXPECT_THROW(store.publish(std::move(writer),
                               [] {
                                   const volatile bool refuse = true;
                                   if (refuse) {
                                       throw std::runtime_error("durability hook");
                                   }
                               }),
                 std::runtime_error);
    EXPECT_EQ(writer.number(), candidate);
    EXPECT_EQ(store.latest().number(), before);
    const auto published = store.publish(std::move(writer));
    EXPECT_EQ(published.number(), candidate);
    EXPECT_THROW(writer.number(), g::InvalidUse);
    auto abandoned = store.begin();
    EXPECT_EQ(abandoned.number(), candidate.next());
    store.abandon(std::move(abandoned));
    EXPECT_THROW(abandoned.number(), g::InvalidUse);
    EXPECT_EQ(store.latest().number(), candidate);
}
