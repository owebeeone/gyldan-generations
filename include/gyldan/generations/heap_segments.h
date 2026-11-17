#pragma once
#include <array>
#include <atomic>
#include <cstring>
#include <memory>
#include <new>
#include <optional>
#include <vector>
#include <gyldan/generations/address_table.h>
#include <gyldan/generations/descriptor.h>

namespace gyldan::generations {
class HeapSegments {
  public:
    struct context;

    struct Located {
        context *space;
        SegmentNumber segment;
        base::ByteOffset offset;
    };

  private:
    struct Segment {
        context *owner;
        SegmentNumber number;
        SegmentSize size;
        std::byte *bytes;
        std::unique_ptr<std::atomic<detail::AllocationHeader *>[]> allocations;

        Segment(context *owner_value, SegmentNumber number_value, SegmentSize size_value)
            : owner(owner_value), number(number_value), size(size_value),
              bytes(static_cast<std::byte *>(::operator new(
                  static_cast<std::size_t>(detail::raw(size)), std::align_val_t{4096}))),
              allocations(nullptr) {
            try {
                allocations = std::make_unique<std::atomic<detail::AllocationHeader *>[]>(
                    static_cast<std::size_t>(detail::raw(size) / 8));
            } catch (...) {
                ::operator delete(bytes, std::align_val_t{4096});
                throw;
            }
            // Only headers are initialized now; bodies are initialized per allocation.
            std::memset(bytes, 0, static_cast<std::size_t>(detail::first_object));
        }

        ~Segment() {
            const auto first = reinterpret_cast<std::uintptr_t>(bytes) >> 12;
            const auto pages = detail::raw(size) >> 12;
            if (registered) {
                for (std::uint64_t page = 0; page < pages; ++page) {
                    registry().install(first + page, nullptr);
                }
            }
            ::operator delete(bytes, std::align_val_t{4096});
        }

        bool registered = false;
        Segment(const Segment &) = delete;
        Segment &operator=(const Segment &) = delete;
    };

    static detail::AddressTable<Segment> &registry() {
        static detail::AddressTable<Segment> value;
        return value;
    }

  public:
    // This context stays at a stable heap address. Snapshots pin it privately.
    struct context {
        SpaceIdentity identity = SpaceIdentity::fresh();
        SegmentSize capacity;
        std::array<std::atomic<Segment *>, 65536> segments{};
        std::vector<std::unique_ptr<Segment>> retained;
        alignas(8) std::atomic<std::uint64_t> publication{0};

        explicit context(SegmentSize configured) : capacity(configured) {}
    };

    explicit HeapSegments(SegmentSize configured = SegmentSize::standard())
        : state_(std::make_shared<context>(configured)) {}

    static HeapSegments database(SegmentSize configured = SegmentSize::standard());

    std::shared_ptr<context> pin() const noexcept {
        return state_;
    }

    context *context_handle() const noexcept {
        return state_.get();
    }

    static SpaceIdentity identity(context *state) noexcept {
        return state->identity;
    }

    static SegmentSize capacity(context *state) noexcept {
        return state->capacity;
    }

    static auto &publication(context *state) noexcept {
        return state->publication;
    }

    SegmentView view(SegmentNumber number) const {
        return view(state_.get(), number);
    }

    static SegmentView view(context *state, SegmentNumber number) {
        const auto *found = state->segments[detail::raw(number)].load(std::memory_order_acquire);
        return found == nullptr ? SegmentView::unknown()
                                : SegmentView::whole(found->bytes, found->size)
                                      .metadata(found->number, Tier::of(0), found->size);
    }

    static SegmentView create(context *state, SegmentNumber number, SegmentSize size) {
        if (size != state->capacity) {
            throw SegmentRefused(SegmentRefusal::invalid_size);
        }
        if (view(state, number).is_known()) {
            throw SegmentRefused(SegmentRefusal::number_taken);
        }
        state->retained.reserve(state->retained.size() + 1);
        auto segment = std::make_unique<Segment>(state, number, size);
        const auto page = reinterpret_cast<std::uintptr_t>(segment->bytes) >> 12;
        const auto count = detail::raw(size) >> 12;
        for (std::uint64_t index = 0; index < count; ++index) {
            registry().prepare(page + index);
        }
        for (std::uint64_t index = 0; index < count; ++index) {
            registry().install(page + index, segment.get());
        }
        segment->registered = true;
        auto result = SegmentView::whole(segment->bytes, size).metadata(number, Tier::of(0), size);
        state->segments[detail::raw(number)].store(segment.get(), std::memory_order_release);
        state->retained.push_back(std::move(segment));
        return result;
    }

    static std::optional<Located> locate(const void *address) noexcept {
        const auto raw_address = reinterpret_cast<std::uintptr_t>(address);
        auto *found = registry().find(raw_address >> 12);
        if (found == nullptr) {
            return std::nullopt;
        }
        const auto start = reinterpret_cast<std::uintptr_t>(found->bytes);
        if (raw_address < start || raw_address - start >= detail::raw(found->size)) {
            return std::nullopt;
        }
        return Located{found->owner, found->number, base::ByteOffset::at(raw_address - start)};
    }

    static void register_allocation(context *state, SegmentNumber number, base::ByteOffset offset,
                                    base::ByteCount bytes,
                                    detail::AllocationHeader *header) noexcept {
        auto *segment = state->segments[detail::raw(number)].load(std::memory_order_acquire);
        const auto first = detail::raw(offset) / 8;
        const auto last = (detail::raw(offset) + detail::raw(bytes) + 7) / 8;
        for (auto slot = first; slot < last; ++slot) {
            segment->allocations[static_cast<std::size_t>(slot)].store(header,
                                                                       std::memory_order_release);
        }
    }

    static detail::AllocationHeader *allocation_at(context *state, SegmentNumber number,
                                                   base::ByteOffset offset) {
        auto *segment = state->segments[detail::raw(number)].load(std::memory_order_acquire);
        if (segment == nullptr || detail::raw(offset) >= detail::raw(segment->size)) {
            return nullptr;
        }
        return segment->allocations[static_cast<std::size_t>(detail::raw(offset) / 8)].load(
            std::memory_order_acquire);
    }

    static constexpr bool sealing_supported = false;

  private:
    std::shared_ptr<context> state_;
};

static_assert(DatabaseSpace<HeapSegments>);

inline HeapSegments HeapSegments::database(SegmentSize configured) {
    HeapSegments space(configured);
    auto *state = space.context_handle();
    auto view = create(state, SegmentNumber::control(), configured);
    constexpr auto offset = detail::first_object + sizeof(detail::AllocationHeader);
    auto *header = std::construct_at(
        reinterpret_cast<detail::AllocationHeader *>(view.base() + detail::first_object));
    header->kind = detail::allocation_kind;
    header->size = std::uint64_t{sizeof(GenerationDescriptor)};
    header->alignment = std::uint64_t{8};
    header->generation = std::uint64_t{1};
    header->valid = std::uint64_t{1};
    auto *descriptor =
        std::construct_at(reinterpret_cast<GenerationDescriptor *>(view.base() + offset));
    descriptor->initialize(GenerationNumber::first(),
                           SegmentPtr<GenerationDescriptor, HeapSegments>::null(),
                           AllocationMark::start(), RootValues<HeapSegments>{});
    register_allocation(state, SegmentNumber::control(), base::ByteOffset::at(offset),
                        base::ByteCount::of<GenerationDescriptor>(), header);
    publication(state).store(detail::wire(offset), std::memory_order_release);
    return space;
}

} // namespace gyldan::generations
