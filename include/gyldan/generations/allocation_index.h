#pragma once
#include <cstring>
#include <gyldan/generations/segment_space.h>

namespace gyldan::generations {
using AllocationMetadata = detail::AllocationHeader;

// Process-private holder lookup. Prefix parsing belongs to generations, not
// to a file provider. No address is persisted in this index.
class AllocationIndex {
    std::unique_ptr<std::atomic<AllocationMetadata *>[]> entries_;
    base::ByteCount capacity_;
    // End of the scanned prefix, starting at the view's first object: a scan has
    // validated and indexed every allocation in it, and each one ends within it.
    // Zero until a scan validates an allocation.
    std::atomic<std::uint64_t> scanned_{0};

    void fill(std::uint64_t first, std::uint64_t end, AllocationMetadata *header) noexcept {
        for (auto at = first; at < end; ++at) {
            entries_[at].store(header, std::memory_order_release);
        }
    }

    // Releases this thread's entries to any find that acquires the new end.
    void advance(std::uint64_t to) noexcept {
        auto seen = scanned_.load(std::memory_order_relaxed);
        while (seen < to && !scanned_.compare_exchange_weak(seen, to, std::memory_order_release,
                                                            std::memory_order_relaxed)) {
        }
    }

    void lower(std::uint64_t to) noexcept {
        auto seen = scanned_.load(std::memory_order_relaxed);
        while (seen > to && !scanned_.compare_exchange_weak(seen, to, std::memory_order_acq_rel,
                                                            std::memory_order_relaxed)) {
        }
    }

  public:
    explicit AllocationIndex(base::ByteCount capacity)
        : entries_(std::make_unique<std::atomic<AllocationMetadata *>[]>(
              static_cast<std::size_t>(detail::raw(capacity) / 8))),
          capacity_(capacity) {}

    void clear() noexcept {
        for (std::uint64_t i = 0; i < detail::raw(capacity_) / 8; ++i) {
            entries_[i].store(nullptr, std::memory_order_relaxed);
        }
        scanned_.store(0, std::memory_order_relaxed);
    }

    void insert(base::ByteOffset offset, base::ByteCount size,
                AllocationMetadata *header) noexcept {
        const auto first = detail::raw(offset) / 8;
        const auto end = (detail::raw(offset) + detail::raw(size) + 7) / 8;
        // Bytes below the scanned prefix are reused only after a rewind. The
        // prefix then ends at this allocation's header.
        constexpr auto header_size = std::uint64_t{sizeof(AllocationMetadata)};
        lower(detail::raw(offset) > header_size ? detail::raw(offset) - header_size : 0);
        fill(first, end, header);
    }

    AllocationMetadata *find(SegmentView view, base::ByteOffset offset) {
        const auto at = detail::raw(offset);
        if (at >= detail::raw(capacity_)) {
            return nullptr;
        }
        if (auto *cached = entries_[at / 8].load(std::memory_order_acquire)) {
            return cached;
        }
        auto cursor = detail::raw(view.first_object());
        const auto end = detail::raw(view.end());
        // Rescanning a prefix that ends within this view would repeat the same
        // successes. A view that ends before the prefix is scanned from its start.
        if (const auto scanned = scanned_.load(std::memory_order_acquire);
            scanned > cursor && scanned <= end) {
            if (at < scanned) {
                // A concurrent scan may have indexed this entry since the first load.
                return entries_[at / 8].load(std::memory_order_acquire);
            }
            cursor = scanned;
        }
        while (cursor <= at && cursor + sizeof(AllocationMetadata) <= end) {
            AllocationMetadata header;
            std::memcpy(&header, view.base() + cursor, sizeof(header));
            if (header.kind.value() != detail::allocation_kind) {
                if (header.kind.value() != 0) {
                    throw base::Damaged(base::Damage::unknown_kind);
                }
                cursor += 8;
                continue;
            }
            const auto payload = cursor + sizeof(header);
            if (header.size.value() == 0 || header.size.value() > end - payload) {
                throw base::Damaged(base::Damage::invalid_value);
            }
            auto *found = reinterpret_cast<AllocationMetadata *>(view.base() + cursor);
            const auto next = (payload + header.size.value() + 7) & ~std::uint64_t{7};
            fill(payload / 8, next / 8, found);
            advance(next);
            if (at >= payload && at - payload < header.size.value()) {
                return found;
            }
            cursor = next;
        }
        return nullptr;
    }
};
} // namespace gyldan::generations
