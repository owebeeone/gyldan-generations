#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <gyldan/generations/segment_space.h>

namespace gyldan::generations {
using AllocationMetadata = detail::AllocationHeader;

// Process-private index for mapped segments. A set bit identifies an aligned
// payload start, never a persisted address. A hit still needs a header check
// because alignment gaps and metadata are not part of the preceding payload.
class AllocationIndex {
    using Word = std::atomic<std::uint64_t>;
    static_assert(Word::is_always_lock_free);
    static constexpr std::uint64_t none = ~std::uint64_t{0};

    // Each level consumes six address bits, including the topmost word.
    static constexpr std::size_t max_levels = (std::numeric_limits<std::uint64_t>::digits + 5) / 6;

    base::ByteCount capacity_;
    std::unique_ptr<Word[]> words_;
    std::size_t depth_ = 0;
    std::size_t count_ = 0;
    // A scan publishes the end only after marking each validated allocation.
    // Direct writer inserts may also be present above this prefix.
    std::atomic<std::uint64_t> scanned_{0};
    std::uint64_t writer_end_ = 0; // sole writer, reset at detach

    std::array<std::size_t, max_levels> starts_{};

    // One bit per aligned payload start. Each summary marks non-empty words below.
    void mark(std::uint64_t bit) noexcept {
        for (std::size_t level = 0; level < depth_; ++level) {
            auto &word = words_[starts_[level] + bit / 64];
            const auto mask = std::uint64_t{1} << (bit % 64);
            if ((word.load(std::memory_order_acquire) & mask) == 0) {
                word.fetch_or(mask, std::memory_order_release);
            }
            bit /= 64;
        }
    }

    std::uint64_t previous(std::uint64_t bit) const noexcept {
        for (std::size_t level = 0; level < depth_; ++level) {
            const auto i = bit / 64;
            const auto mask = none >> (63 - bit % 64);
            auto bits = words_[starts_[level] + i].load(std::memory_order_acquire) & mask;
            if (bits != 0) {
                auto result = i * 64 + 63 - static_cast<std::uint64_t>(std::countl_zero(bits));
                while (level != 0) {
                    --level;
                    bits = words_[starts_[level] + result].load(std::memory_order_acquire);
                    if (bits == 0) {
                        return none;
                    }
                    result = result * 64 + 63 - static_cast<std::uint64_t>(std::countl_zero(bits));
                }
                return result;
            }
            if (i == 0) {
                break;
            }
            bit = i - 1;
        }
        return none;
    }

    // Remove only the reused suffix. Preserve partial summary words and any
    // concurrent reader's marks for the committed prefix.
    void truncate(std::uint64_t first, std::uint64_t limit) noexcept {
        for (std::size_t level = 0; level < depth_ && first < limit; ++level) {
            const auto last = (limit + 63) / 64;
            auto *words = words_.get() + starts_[level];
            const auto begin = first / 64;
            const auto keep = (std::uint64_t{1} << (first % 64)) - 1;
            words[begin].fetch_and(keep, std::memory_order_acq_rel);
            for (auto i = begin + 1; i < last; ++i) {
                words[i].store(0, std::memory_order_release);
            }
            // A partial word can still cover live objects, or acquire a mark
            // before the next level is cleared. Retain its summary bit.
            first = begin + (keep != 0);
            limit = last;
        }
    }

    void advance(std::uint64_t to) noexcept {
        auto seen = scanned_.load(std::memory_order_relaxed);
        while (seen < to && !scanned_.compare_exchange_weak(seen, to, std::memory_order_release,
                                                            std::memory_order_relaxed)) {
        }
    }

  public:
    explicit AllocationIndex(base::ByteCount capacity) : capacity_(capacity) {
        auto n = detail::raw(capacity) / 8 + (detail::raw(capacity) % 8 != 0);
        do {
            n = (n + 63) / 64;
            starts_[depth_++] = count_;
            count_ += n;
        } while (n > 1);
        words_ = std::make_unique<Word[]>(count_);
    }

    // Called on detach, after the provider has released all users of this mapping.
    void clear() noexcept {
        for (std::size_t i = 0; i < count_; ++i) {
            words_[i].store(0, std::memory_order_relaxed);
        }
        writer_end_ = 0;
        scanned_.store(0, std::memory_order_relaxed);
    }

    void insert(base::ByteOffset offset, base::ByteCount size, AllocationMetadata *) noexcept {
        const auto payload = detail::raw(offset);
        const auto to = payload - sizeof(AllocationMetadata);
        auto seen = scanned_.load(std::memory_order_acquire);
        while (seen > to && !scanned_.compare_exchange_weak(seen, to, std::memory_order_acq_rel,
                                                            std::memory_order_acquire)) {
        }
        const auto old = std::max(seen, writer_end_);
        if (old > to) {
            truncate(to / 8, (old + 7) / 8);
        }
        mark(payload / 8);
        writer_end_ = payload + detail::raw(size);
    }

    AllocationMetadata *find(const SegmentView &view, base::ByteOffset offset) {
        const auto at = detail::raw(offset);
        if (at >= detail::raw(capacity_)) {
            return nullptr;
        }
        // Shift the queried slot to bit 63. CLZ now measures the distance
        // in slots to its closest preceding start in this word.
        const auto slot = at / 8;
        const auto i = slot / 64;
        const auto here = words_[i].load(std::memory_order_acquire) << (63 - slot % 64);
        // Both candidate words are adjacent. Read them independently so the
        // second access need not wait for a branch on the first load.
        const auto prior =
            i == 0 ? std::uint64_t{0} : words_[i - 1].load(std::memory_order_acquire);
        const auto bits = here != 0 ? here : prior;
        if (bits != 0) {
            const auto high = here != 0 ? slot : i * 64 - 1;
            const auto payload = (high - static_cast<std::uint64_t>(std::countl_zero(bits))) * 8;
            if (auto *header = holder(view, at, payload)) {
                return header;
            }
        }
        return resolve(view, at);
    }

  private:
    static AllocationMetadata *holder(const SegmentView &view, std::uint64_t at,
                                      std::uint64_t payload) noexcept {
        const auto end = detail::raw(view.end());
        if (payload < detail::raw(view.first_object()) + sizeof(AllocationMetadata) ||
            payload > end) {
            return nullptr;
        }
        auto *header = reinterpret_cast<AllocationMetadata *>(view.base() + payload -
                                                              sizeof(AllocationMetadata));
        const auto size = header->size.value();
        if (at - payload < size && size <= end - payload &&
            header->kind.value() == detail::allocation_kind) {
            return header;
        }
        return nullptr;
    }

    AllocationMetadata *resolve(const SegmentView &view, std::uint64_t at) {
        const auto end = detail::raw(view.end());
        auto cursor = detail::raw(view.first_object());
        if (at < cursor) {
            return nullptr;
        }
        // A concurrent reader can publish a new prefix after the first probe.
        // Acquire that prefix before retrying the lookup across all levels.
        const auto scanned = scanned_.load(std::memory_order_acquire);
        const auto bit = previous(at / 8);
        if (bit != none) {
            if (auto *header = holder(view, at, bit * 8)) {
                return header;
            }
        }
        if (scanned > cursor && scanned <= end) {
            if (at < scanned) {
                return nullptr;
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
            const auto next = (payload + header.size.value() + 7) & ~std::uint64_t{7};
            mark(payload / 8);
            advance(next);
            if (at >= payload && at - payload < header.size.value()) {
                return reinterpret_cast<AllocationMetadata *>(view.base() + cursor);
            }
            cursor = next;
        }
        return nullptr;
    }
};
} // namespace gyldan::generations
