#include "allocation_probe.h"
#include <atomic>
#include <cstdint>
#include <cstring>
#include <thread>
#include <variant>
#include <vector>
#include <gtest/gtest.h>
#include <gyldan/generations/allocation_index.h>

namespace g = gyldan::generations;
namespace b = gyldan::base;

namespace {
constexpr std::uint64_t header_size = sizeof(g::AllocationMetadata);
constexpr std::uint64_t first_object = g::detail::first_object;
constexpr std::uint64_t object_data = 0xa5a5a5a5a5a5a5a5ULL;
constexpr std::uint64_t unknown_kind = 0x0123456789abcdefULL;

using Outcome = std::variant<g::AllocationMetadata *, b::Damage>;
const Outcome no_holder{static_cast<g::AllocationMetadata *>(nullptr)};

struct Placed {
    std::uint64_t header;
    std::uint64_t payload;
    std::uint64_t size;
    std::uint64_t end; // 8-aligned, where the bump allocator places the next header
};

// Segment bytes written as the bump allocator writes them.
class Image {
    std::vector<std::uint64_t> words_;

  public:
    explicit Image(std::uint64_t bytes) : words_(static_cast<std::size_t>(bytes / 8)) {}

    std::byte *base() noexcept {
        return reinterpret_cast<std::byte *>(words_.data());
    }

    std::uint64_t bytes() const noexcept {
        return std::uint64_t{words_.size()} * 8;
    }

    b::ByteCount capacity() const noexcept {
        return b::ByteCount::bytes(bytes());
    }

    g::SegmentView view() noexcept {
        return view_to(bytes());
    }

    g::SegmentView view_to(std::uint64_t end) noexcept {
        return g::SegmentView::bounded(base(), b::ByteOffset::at(end));
    }

    g::AllocationMetadata *header(const Placed &placed) noexcept {
        return reinterpret_cast<g::AllocationMetadata *>(base() + placed.header);
    }

    void put(std::uint64_t at, std::uint64_t kind, std::uint64_t size) {
        g::AllocationMetadata header{};
        header.kind = kind;
        header.size = size;
        header.alignment = std::uint64_t{8};
        header.valid = std::uint64_t{1};
        std::memcpy(base() + at, &header, sizeof(header));
    }

    // Zeroes from `at` like the allocator, then writes one allocation there.
    Placed place(std::uint64_t at, std::uint64_t size) {
        const Placed placed{at, at + header_size, size,
                            (at + header_size + size + 7) & ~std::uint64_t{7}};
        fill(at, placed.end, 0);
        put(at, g::detail::allocation_kind, size);
        return placed;
    }

    std::vector<Placed> lay_out(const std::vector<std::uint64_t> &sizes) {
        std::vector<Placed> result;
        auto at = first_object;
        for (const auto size : sizes) {
            result.push_back(place(at, size));
            at = result.back().end;
        }
        return result;
    }

    void fill(std::uint64_t from, std::uint64_t to, std::uint64_t word) noexcept {
        for (auto at = from / 8; at < to / 8; ++at) {
            words_[static_cast<std::size_t>(at)] = word;
        }
    }
};

Outcome lookup(g::AllocationIndex &index, g::SegmentView view, std::uint64_t at) {
    try {
        return index.find(view, b::ByteOffset::at(at));
    } catch (const b::Damaged &error) {
        return error.reason();
    }
}

// The full scan of the view's current bytes that a lookup performs without
// any scanned prefix or indexed entry.
Outcome rescanned(Image &image, g::SegmentView view, std::uint64_t at) {
    g::AllocationIndex fresh(image.capacity());
    return lookup(fresh, view, at);
}

Outcome holder(Image &image, const Placed &placed) {
    return image.header(placed);
}
} // namespace

TEST(AllocationIndex, AscendingLookupsResumeAfterTheScannedPrefix) {
    Image image(64 * 1024);
    std::vector<std::uint64_t> sizes;
    for (std::uint64_t i = 0; i < 40; ++i) {
        sizes.push_back(8 + (i % 5) * 20);
    }
    const auto placed = image.lay_out(sizes);
    for (const auto &each : placed) {
        image.fill(each.payload, each.end, object_data);
    }

    g::AllocationIndex index(image.capacity());
    for (const auto &each : placed) {
        EXPECT_EQ(lookup(index, image.view(), each.payload + each.size - 1), holder(image, each));
        EXPECT_EQ(lookup(index, image.view(), each.payload), holder(image, each));
    }

    // Damage to bytes that an earlier scan validated is not seen again: the
    // second half resumes where the first half ended.
    g::AllocationIndex resumed(image.capacity());
    for (std::size_t i = 0; i < placed.size() / 2; ++i) {
        EXPECT_EQ(lookup(resumed, image.view(), placed[i].payload), holder(image, placed[i]));
    }
    image.put(placed.front().header, unknown_kind, placed.front().size);
    for (std::size_t i = placed.size() / 2; i < placed.size(); ++i) {
        EXPECT_EQ(lookup(resumed, image.view(), placed[i].payload), holder(image, placed[i]));
    }
    EXPECT_EQ(rescanned(image, image.view(), placed.back().payload),
              Outcome{b::Damage::unknown_kind});
}

TEST(AllocationIndex, LookupBelowTheScannedPrefixWithoutHolderReturnsNull) {
    Image image(64 * 1024);
    const auto first = image.place(first_object, 24);
    const auto gap = first.end;
    const auto second = image.place(gap + 24, 16);
    const auto third = image.place(second.end, 40);
    image.fill(first.payload, first.end, object_data);
    image.fill(second.payload, second.end, object_data);
    image.fill(third.payload, third.end, object_data);

    g::AllocationIndex index(image.capacity());
    EXPECT_EQ(lookup(index, image.view(), third.payload), holder(image, third));
    for (const auto at : {std::uint64_t{0}, first_object - 8, first.header, first.header + 32, gap,
                          gap + 16, second.header, second.header + 56, third.header}) {
        EXPECT_EQ(lookup(index, image.view(), at), no_holder) << at;
        EXPECT_EQ(rescanned(image, image.view(), at), no_holder) << at;
    }
    EXPECT_EQ(lookup(index, image.view(), image.bytes()), no_holder);
    EXPECT_EQ(lookup(index, image.view(), second.payload + 15), holder(image, second));

    // A miss below the prefix is answered from the index alone.
    image.put(first.header, unknown_kind, first.size);
    EXPECT_EQ(lookup(index, image.view(), gap), no_holder);
    EXPECT_EQ(rescanned(image, image.view(), gap), Outcome{b::Damage::unknown_kind});
}

TEST(AllocationIndex, DamagedHeaderStaysTheFirstFailure) {
    Image image(64 * 1024);
    const auto placed = image.lay_out({32, 32, 32, 32, 32});
    const auto &broken = placed[2];
    const auto &short_size = placed[3];
    const auto &last = placed[4];
    image.put(broken.header, unknown_kind, broken.size);
    image.put(short_size.header, g::detail::allocation_kind, 0);

    g::AllocationIndex index(image.capacity());
    EXPECT_EQ(lookup(index, image.view(), placed[0].payload), holder(image, placed[0]));
    EXPECT_EQ(lookup(index, image.view(), placed[1].payload), holder(image, placed[1]));
    for (int attempt = 0; attempt < 2; ++attempt) {
        EXPECT_EQ(lookup(index, image.view(), last.payload), Outcome{b::Damage::unknown_kind});
        EXPECT_EQ(rescanned(image, image.view(), last.payload), Outcome{b::Damage::unknown_kind});
    }
    EXPECT_EQ(lookup(index, image.view(), placed[1].payload + 31), holder(image, placed[1]));

    // The prefix never passes a header that failed validation, so each later
    // failure is found where a full scan finds it.
    image.put(broken.header, g::detail::allocation_kind, broken.size);
    EXPECT_EQ(lookup(index, image.view(), last.payload), Outcome{b::Damage::invalid_value});
    EXPECT_EQ(rescanned(image, image.view(), last.payload), Outcome{b::Damage::invalid_value});
    image.put(short_size.header, g::detail::allocation_kind, image.bytes());
    EXPECT_EQ(lookup(index, image.view(), last.payload), Outcome{b::Damage::invalid_value});
    EXPECT_EQ(rescanned(image, image.view(), last.payload), Outcome{b::Damage::invalid_value});

    image.put(short_size.header, g::detail::allocation_kind, short_size.size);
    EXPECT_EQ(lookup(index, image.view(), last.payload), holder(image, last));
    EXPECT_EQ(lookup(index, image.view(), broken.payload), holder(image, broken));
    EXPECT_EQ(lookup(index, image.view(), short_size.payload), holder(image, short_size));
}

TEST(AllocationIndex, RewindThenReallocateLowersTheScannedPrefix) {
    Image image(64 * 1024);
    g::AllocationIndex index(image.capacity());
    const auto allocate = [&](std::uint64_t at, std::uint64_t size) {
        const auto placed = image.place(at, size);
        index.insert(b::ByteOffset::at(placed.payload), b::ByteCount::bytes(size),
                     image.header(placed));
        image.fill(placed.payload, placed.end, object_data);
        return placed;
    };
    const auto first = allocate(first_object, 32);
    const auto rewound = allocate(first.end, 256);
    const auto stale = allocate(rewound.end, 32);
    EXPECT_EQ(lookup(index, image.view(), stale.end + 64), no_holder);

    // A smaller reallocation leaves earlier object bytes after it.
    const auto smaller = allocate(first.end, 64);
    EXPECT_EQ(lookup(index, image.view(), smaller.payload), holder(image, smaller));
    EXPECT_EQ(rescanned(image, image.view(), stale.header), Outcome{b::Damage::unknown_kind});
    EXPECT_EQ(lookup(index, image.view(), stale.header), Outcome{b::Damage::unknown_kind});

    // A larger reallocation covers the old extent with new object bytes.
    const auto larger = allocate(first.end, 512);
    const auto next = allocate(larger.end, 16);
    for (const auto at : {next.header, next.end, next.end + 64}) {
        EXPECT_EQ(rescanned(image, image.view(), at), no_holder) << at;
        EXPECT_EQ(lookup(index, image.view(), at), no_holder) << at;
    }
    EXPECT_EQ(lookup(index, image.view(), stale.header), holder(image, larger));
    EXPECT_EQ(lookup(index, image.view(), next.payload), holder(image, next));
}

TEST(AllocationIndex, ConcurrentFindsNeverMissAnIndexedAllocation) {
    Image image(1024 * 1024);
    std::vector<std::uint64_t> sizes;
    for (std::uint64_t used = first_object, i = 0;; ++i) {
        const auto size = 8 + (i % 9) * 8;
        if (used + header_size + size > image.bytes()) {
            break;
        }
        sizes.push_back(size);
        used = (used + header_size + size + 7) & ~std::uint64_t{7};
    }
    const auto placed = image.lay_out(sizes);
    for (const auto &each : placed) {
        image.fill(each.payload, each.end, object_data);
    }

    constexpr std::size_t threads = 8;
    g::AllocationIndex index(image.capacity());
    std::atomic<std::uint64_t> wrong{0};
    for (int round = 0; round < 12; ++round) {
        index.clear();
        std::atomic<std::size_t> ready{0};
        std::vector<std::thread> workers;
        for (std::size_t worker = 0; worker < threads; ++worker) {
            workers.emplace_back([&, worker] {
                ready.fetch_add(1);
                while (ready.load() < threads) {
                    std::this_thread::yield();
                }
                const auto count = placed.size();
                for (std::size_t step = 0; step < count; ++step) {
                    const auto &each = placed[(worker * count / threads + step) % count];
                    const auto view = image.view();
                    if (index.find(view, b::ByteOffset::at(each.payload + each.size - 1)) !=
                        image.header(each)) {
                        wrong.fetch_add(1);
                    }
                    if (index.find(view, b::ByteOffset::at(each.header)) != nullptr) {
                        wrong.fetch_add(1);
                    }
                }
            });
        }
        for (auto &worker : workers) {
            worker.join();
        }
    }
    EXPECT_EQ(wrong.load(), 0U);
}

TEST(AllocationIndex, ClearForgetsTheScannedPrefix) {
    Image image(64 * 1024);
    const auto placed = image.lay_out({32, 48, 64});
    g::AllocationIndex index(image.capacity());
    EXPECT_EQ(lookup(index, image.view(), placed[2].payload), holder(image, placed[2]));

    index.clear();
    EXPECT_EQ(lookup(index, image.view(), placed[1].payload), holder(image, placed[1]));
    EXPECT_EQ(lookup(index, image.view(), placed[0].header), no_holder);

    index.clear();
    image.put(placed[0].header, unknown_kind, placed[0].size);
    EXPECT_EQ(lookup(index, image.view(), placed[1].payload), Outcome{b::Damage::unknown_kind});
    EXPECT_EQ(rescanned(image, image.view(), placed[1].payload), Outcome{b::Damage::unknown_kind});
}

TEST(AllocationIndex, ViewEndingBeforeTheScannedPrefixScansFromTheFirstObject) {
    Image image(64 * 1024);
    const auto placed = image.lay_out({32, 256});
    const auto &cut = placed[1];
    g::AllocationIndex index(image.capacity());
    EXPECT_EQ(lookup(index, image.view(), cut.payload), holder(image, cut));

    // A sealed view can end before allocations an earlier scan validated.
    const auto sealed = image.view_to(cut.payload + 64);
    EXPECT_EQ(rescanned(image, sealed, cut.header), Outcome{b::Damage::invalid_value});
    EXPECT_EQ(lookup(index, sealed, cut.header), Outcome{b::Damage::invalid_value});
    EXPECT_EQ(lookup(index, sealed, placed[0].payload), holder(image, placed[0]));
    EXPECT_EQ(lookup(index, image.view(), cut.header), no_holder);
}

TEST(AllocationIndex, LateReadAcrossMegabytesDoesNotAllocate) {
    Image image(4 * 1024 * 1024);
    const auto first = image.place(first_object, 64);
    const auto wide = image.place(first.end, image.bytes() - first.end - 4096);
    image.fill(wide.payload, wide.end, object_data);
    const auto last = image.place(wide.end, 48);
    const auto middle = b::ByteOffset::at(image.bytes() / 2);
    const auto early = b::ByteOffset::at(first.payload);
    const auto late = b::ByteOffset::at(last.payload);
    g::AllocationIndex index(image.capacity());

    begin_allocation_probe();
    auto *found = index.find(image.view(), late);
    const auto attempts = end_allocation_probe();
    EXPECT_EQ(b::NumberAccess::raw(attempts), 0U);
    EXPECT_EQ(found, image.header(last));
    EXPECT_EQ(index.find(image.view(), middle), image.header(wide));
    EXPECT_EQ(index.find(image.view(), early), image.header(first));

    index.clear();
    image.fill(first_object, image.bytes(), 0);
    EXPECT_EQ(index.find(image.view(), late), nullptr);
}

TEST(AllocationIndex, HeaderStraddlingAWordBoundaryDoesNotBelongToItsPayload) {
    Image image(64 * 1024);
    const auto crossing = image.place(8192 - 32, 48);
    const auto last = image.place(16384, 48);
    g::AllocationIndex index(image.capacity());
    EXPECT_EQ(lookup(index, image.view(), last.payload), holder(image, last));
    EXPECT_EQ(lookup(index, image.view(), 8192), no_holder);
    EXPECT_EQ(lookup(index, image.view(), crossing.payload + 16), holder(image, crossing));
    EXPECT_EQ(lookup(index, image.view(), crossing.end), no_holder);
}

TEST(AllocationIndex, RewindReplacesLargeHolderAndRetainsEarlierStarts) {
    Image image(64 * 1024);
    const auto kept = image.place(first_object, 32);
    const auto original = image.place(kept.end, 24000);
    auto tail = image.place(original.end, 40);
    g::AllocationIndex index(image.capacity());
    EXPECT_EQ(lookup(index, image.view(), tail.payload), holder(image, tail));

    EXPECT_EQ(lookup(index, image.view(), kept.payload), holder(image, kept));
    EXPECT_EQ(lookup(index, image.view(), 8256), holder(image, original));

    image.fill(kept.end, image.bytes(), 0);
    const auto smaller = image.place(kept.end, 24);
    index.insert(b::ByteOffset::at(smaller.payload), b::ByteCount::bytes(smaller.size),
                 image.header(smaller));
    const auto replacement = image.place(8192, 384);
    tail = image.place(32768, 40);
    EXPECT_EQ(lookup(index, image.view(), tail.payload), holder(image, tail));
    image.put(smaller.header, unknown_kind, smaller.size);
    EXPECT_EQ(lookup(index, image.view(), kept.payload), holder(image, kept));
    EXPECT_EQ(lookup(index, image.view(), replacement.header), no_holder);
    EXPECT_EQ(lookup(index, image.view(), replacement.payload), holder(image, replacement));
}

TEST(AllocationIndex, BitmapLongGapsAndFullWordBoundaries) {
    Image image(4 * 1024 * 1024);
    const auto first = image.place(first_object, 256);
    const auto big = image.place(32768 - header_size, 3 * 1024 * 1024 + 3);
    const auto tail = image.place(big.end + 4096, 20);
    g::AllocationIndex index(image.capacity());
    for (auto item : {first, big, tail}) {
        index.insert(b::ByteOffset::at(item.payload), b::ByteCount::bytes(item.size),
                     image.header(item));
    }
    for (auto slot = big.payload; slot < big.payload + big.size; slot += 511) {
        ASSERT_EQ(lookup(index, image.view(), slot), holder(image, big));
    }
    EXPECT_EQ(lookup(index, image.view(), big.payload + big.size - 1), holder(image, big));
    EXPECT_EQ(lookup(index, image.view(), big.payload + big.size), no_holder);
    EXPECT_EQ(lookup(index, image.view(), tail.header), no_holder);
    EXPECT_EQ(lookup(index, image.view(), tail.payload), holder(image, tail));
    image.fill(big.header, image.bytes(), 0);
    const auto replacement = image.place(big.header, 3 * 1024 * 1024 + 16384);
    index.insert(b::ByteOffset::at(replacement.payload), b::ByteCount::bytes(replacement.size),
                 image.header(replacement));
    EXPECT_EQ(lookup(index, image.view(), tail.payload), holder(image, replacement));
    EXPECT_EQ(lookup(index, image.view(), first.payload), holder(image, first));
}

TEST(AllocationIndex, FirstWordAndNeighbourRespectGapsAndFutureStarts) {
    Image image(8192);
    // Body at zero exercises the first word, which has no preceding word.
    const auto view = image.view().body_start(b::ByteOffset::at(0));
    const auto left = image.place(512 - 8 - header_size, 31);
    const auto right = image.place(left.end + 8, 16);
    g::AllocationIndex index(image.capacity());
    EXPECT_EQ(lookup(index, view, 0), no_holder);
    EXPECT_EQ(lookup(index, view, right.payload), holder(image, right));
    // Both start bits are now set. A lookup in word one must mask the
    // later start and find the object that began at the last bit of word zero.
    EXPECT_EQ(lookup(index, view, 512), holder(image, left));
    EXPECT_EQ(lookup(index, view, left.payload + left.size - 1), holder(image, left));
    EXPECT_EQ(lookup(index, view, left.payload + left.size), no_holder);
    EXPECT_EQ(lookup(index, view, right.header), no_holder);
    EXPECT_EQ(lookup(index, view, right.payload), holder(image, right));
}
