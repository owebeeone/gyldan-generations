#include <gtest/gtest.h>
#include <gyldan/generations/generations.h>

namespace {
namespace g = gyldan::generations;
namespace b = gyldan::base;
using Word = b::Fixed<b::WireU64>;
using Heap = g::GenerationStore<g::HeapSegments, g::HeapLock, g::Checking::checked>;

void put_word(std::span<std::uint8_t> bytes, std::uint64_t value) {
    for (std::size_t i = bytes.size(); i != 0; --i) {
        bytes[i - 1] = static_cast<std::uint8_t>(value & 255);
        value >>= 8;
    }
}

template <std::size_t N> void rechecksum(std::array<std::uint8_t, N> &bytes) {
    put_word(std::span(bytes).subspan(184, 4),
             b::NumberAccess::raw(b::Crc32c::of(b::ByteView(bytes).first(184))));
}

struct ProbeFailure {};

TEST(Checkpoint, CandidateHookPreparesBeforeVisibilityAndMayRefusePublication) {
    Heap store(g::SegmentSize::smallest());
    const auto before = store.latest();
    auto tx = store.begin();
    auto value =
        Heap::fixed_ref<Word>::create(tx, [](auto &object) { object = std::uint64_t{73}; });
    tx.set_root(g::RootSlot::at(0), value.ref);
    unsigned hooks = 0;
    EXPECT_THROW(store.publish(std::move(tx),
                               [&](const Heap::published &candidate) {
                                   ++hooks;
                                   EXPECT_EQ(store.latest().number(), before.number());
                                   EXPECT_EQ(candidate.number(), tx.number());
                                   EXPECT_EQ(value.ref.read(candidate)->value(), 73U);
                                   const volatile bool refuse = true;
                                   if (refuse) {
                                       throw ProbeFailure{};
                                   }
                               }),
                 ProbeFailure);
    EXPECT_EQ(hooks, 1U);
    EXPECT_EQ(store.latest().number(), before.number());
    std::optional<g::Checkpoint> prepared;
    const auto published = store.publish(std::move(tx), [&](const Heap::published &candidate) {
        EXPECT_EQ(store.latest().number(), before.number());
        prepared = candidate.snapshot().checkpoint();
    });
    EXPECT_EQ(prepared, published.snapshot().checkpoint());
    EXPECT_EQ(value.ref.read(published)->value(), 73U);
}

class CheckpointSpace : public g::HeapSegments {
    explicit CheckpointSpace(g::HeapSegments base) : HeapSegments(std::move(base)) {}

  public:
    inline static bool refuse_view = false;
    inline static bool refuse_prepare = false;
    inline static bool dispatched = false;
    inline static bool abandoned = false;
    inline static unsigned preparations = 0;
    inline static std::optional<g::Checkpoint> begun, prior, next;
    inline static std::vector<g::UsedExtent> extents;

    static CheckpointSpace database(g::SegmentSize size = g::SegmentSize::standard()) {
        return CheckpointSpace(g::HeapSegments::database(size));
    }

    static g::SegmentView view(context *handle, g::SegmentNumber number) {
        if (refuse_view) {
            throw ProbeFailure{};
        }
        return HeapSegments::view(handle, number);
    }

    static void begin_generation(context *, const g::Checkpoint &base) {
        begun = base;
        dispatched = false;
        abandoned = false;
    }

    static void prepare_checkpoint(context *, const g::Checkpoint &base,
                                   const g::Checkpoint &candidate,
                                   std::span<const g::UsedExtent> used) {
        ++preparations;
        if (refuse_prepare) {
            throw ProbeFailure{};
        }
        prior = base;
        next = candidate;
        extents.assign(used.begin(), used.end());
    }

    static void publication_succeeded(context *) noexcept {
        dispatched = true;
    }

    static void abandon_publication(context *) noexcept {
        abandoned = true;
        begun.reset();
        prior.reset();
        next.reset();
        extents.clear();
    }
};

static_assert(g::CheckpointProvider<CheckpointSpace>);

TEST(Checkpoint, CanonicalRoundTripPreservesSnapshotWithoutOriginalDescriptorRead) {
    Heap store(g::SegmentSize::smallest());
    auto tx = store.begin();
    auto value =
        Heap::fixed_ref<Word>::create(tx, [](auto &object) { object = std::uint64_t{19}; });
    tx.set_root(g::RootSlot::at(0), value.ref);
    const auto published = store.publish(std::move(tx));
    const auto checkpoint = published.snapshot().checkpoint();
    const auto bytes = checkpoint.encode();
    EXPECT_EQ(bytes.size(), b::NumberAccess::raw(g::Checkpoint::encoded_size()));
    EXPECT_EQ(bytes[0], 'g');
    EXPECT_EQ(bytes[7], '1');
    const auto decoded = g::Checkpoint::decode(bytes);
    EXPECT_EQ(decoded, checkpoint);
    EXPECT_EQ(decoded.encode(), bytes);
    const auto restored =
        g::Snapshot<g::HeapSegments, g::Checking::checked>::from_checkpoint(store.space(), decoded);
    EXPECT_EQ(restored.address(), published.snapshot().address());
    EXPECT_EQ(restored.generation(), published.snapshot().generation());
    EXPECT_EQ(restored.allocation_mark(), published.snapshot().allocation_mark());
    EXPECT_EQ(restored.roots(), published.snapshot().roots());
    EXPECT_EQ(restored.resolve(value.ref.location())->value(), 19U);
    for (std::size_t i = 0; i != bytes.size(); ++i) {
        auto damaged = bytes;
        damaged[i] ^= 1;
        EXPECT_THROW(g::Checkpoint::decode(damaged), b::Damaged) << i;
    }
    EXPECT_THROW(g::Checkpoint::decode(b::ByteView(bytes).first(bytes.size() - 1)), b::Damaged);
    b::Bytes trailing(bytes.begin(), bytes.end());
    trailing.push_back(0);
    EXPECT_THROW(g::Checkpoint::decode(trailing), b::Damaged);
}

TEST(Checkpoint, ValidChecksumCannotAuthorizeImpossibleCoordinatesOrCapacity) {
    Heap store(g::SegmentSize::smallest());
    auto tx = store.begin();
    auto value = Heap::fixed_ref<Word>::create(tx);
    tx.set_root(g::RootSlot::at(0), value.ref);
    const auto published = store.publish(std::move(tx));
    const auto original = published.snapshot().checkpoint().encode();
    auto null_address = original;
    put_word(std::span(null_address).subspan(8, 8), 0);
    rechecksum(null_address);
    EXPECT_THROW(g::Checkpoint::decode(null_address), b::Damaged);
    auto cyclic = original;
    std::copy_n(cyclic.begin() + 8, 8, cyclic.begin() + 32);
    rechecksum(cyclic);
    EXPECT_THROW(g::Checkpoint::decode(cyclic), b::Damaged);
    auto future_root = original;
    put_word(std::span(future_root).subspan(56, 8), (std::uint64_t{2} << 48) | 4096);
    rechecksum(future_root);
    EXPECT_THROW(g::Checkpoint::decode(future_root), b::Damaged);
    auto other_capacity = original;
    put_word(std::span(other_capacity).subspan(48, 8), 131072);
    rechecksum(other_capacity);
    const auto decoded = g::Checkpoint::decode(other_capacity);
    EXPECT_THROW((g::Snapshot<g::HeapSegments, g::Checking::checked>::from_checkpoint(store.space(),
                                                                                      decoded)),
                 b::Damaged);
}

TEST(Checkpoint, ExplicitWriterResumeBindsValidatedBaseWithoutProviderAdmission) {
    using Store = g::GenerationStore<CheckpointSpace>;
    Store store(g::SegmentSize::smallest());
    const auto original = store.latest().snapshot().checkpoint();
    std::optional<Store::transaction> tx;
    CheckpointSpace::refuse_view = true;
    EXPECT_THROW(store.latest(), ProbeFailure);
    EXPECT_NO_THROW(tx.emplace(store.begin_from(original)));
    CheckpointSpace::refuse_view = false;
    ASSERT_TRUE(tx);
    EXPECT_EQ(CheckpointSpace::begun, original);
    store.publish(std::move(*tx));
    EXPECT_THROW(store.begin_from(original), g::InvalidUse);
    EXPECT_NO_THROW(store.begin());
}

TEST(Checkpoint, PublishedViewBindsCachedMetadataWithoutReadingLiveDescriptor) {
    using Store = g::GenerationStore<CheckpointSpace>;
    Store store(g::SegmentSize::smallest());
    const auto original = store.latest().snapshot().checkpoint();
    std::optional<Store::published> restored;
    CheckpointSpace::refuse_view = true;
    EXPECT_THROW(store.latest(), ProbeFailure);
    EXPECT_NO_THROW(restored.emplace(store.published_from_checkpoint(original)));
    CheckpointSpace::refuse_view = false;
    ASSERT_TRUE(restored);
    EXPECT_EQ(&restored->owner(), &store);
    EXPECT_EQ(restored->snapshot().checkpoint(), original);
    EXPECT_EQ(restored->number(), store.latest().number());
}

TEST(Checkpoint, OriginPreparationIncludesFrontierAndRetriesFrozenCandidateBeforeHook) {
    using Store = g::GenerationStore<CheckpointSpace>;
    Store store(g::SegmentSize::smallest());
    const auto original = store.latest().snapshot().checkpoint();
    auto tx = store.begin();
    using Bytes = std::array<std::byte, 50000>;
    Store::fixed_ref<Bytes>::create(tx);
    Store::fixed_ref<Bytes>::create(tx);
    CheckpointSpace::refuse_prepare = true;
    unsigned hooks = 0;
    EXPECT_THROW(store.publish(std::move(tx), [&] { ++hooks; }), ProbeFailure);
    EXPECT_EQ(hooks, 0U);
    const auto frozen = tx.mark();
    CheckpointSpace::refuse_prepare = false;
    const auto published = store.publish(std::move(tx), [&] {
        EXPECT_FALSE(CheckpointSpace::dispatched);
        ++hooks;
    });
    EXPECT_EQ(hooks, 1U);
    EXPECT_TRUE(CheckpointSpace::dispatched);
    EXPECT_EQ(tx.mark(), frozen);
    EXPECT_EQ(CheckpointSpace::prior, original);
    EXPECT_EQ(CheckpointSpace::next, published.snapshot().checkpoint());
    ASSERT_EQ(CheckpointSpace::extents.size(), 2U);
    EXPECT_EQ(CheckpointSpace::extents.back().segment,
              published.snapshot().allocation_mark().segment());
    EXPECT_EQ(CheckpointSpace::extents.back().end,
              published.snapshot().allocation_mark().next_free());
}

TEST(Checkpoint, WriterDestructionDiscardsPendingOriginsEvenWhenCommitOutlivesIt) {
    auto space = CheckpointSpace::database(g::SegmentSize::smallest());
    g::HeapLock::Name name;
    using Writer = g::Writer<CheckpointSpace>;
    std::optional<Writer::Commit> held;
    {
        Writer writer(space, name, g::SegmentSize::smallest());
        held.emplace(writer.begin());
        CheckpointSpace::refuse_prepare = true;
        EXPECT_THROW(held->publish(), ProbeFailure);
        CheckpointSpace::refuse_prepare = false;
        EXPECT_TRUE(CheckpointSpace::begun);
    }
    EXPECT_EQ(held->state(), g::CommitState::abandoned);
    EXPECT_TRUE(CheckpointSpace::abandoned);
    EXPECT_FALSE(CheckpointSpace::begun);
    EXPECT_FALSE(CheckpointSpace::prior);
    EXPECT_FALSE(CheckpointSpace::next);
    Writer retry(space, name, g::SegmentSize::smallest());
    EXPECT_NO_THROW(retry.begin());
}
} // namespace
