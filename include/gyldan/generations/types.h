#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <gyldan/base/error.h>
#include <gyldan/base/fixed.h>
#include <gyldan/base/wire.h>
#include <gyldan/base/store_object.h>
#include <gyldan/store/types.h>
#include <gyldan/store/default_check.h>

namespace gyldan::generations {
using Checking = store::Checking;
using store::default_check;
enum class PointerFault {
    offset_zero,
    offset_too_large,
    address_in_no_segment,
    pointer_in_no_segment,
    target_in_no_segment,
    other_space,
    null_dereference,
    unknown_segment,
    inside_headers,
    past_committed_bytes,
    misaligned,
    beyond_generation,
    tier_violation,
    published,
    sealed
};
enum class UsageFault {
    commit_not_open,
    commit_already_open,
    lock_not_held,
    lock_already_held,
    lock_held_for_life,
    commit_still_open,
    publication_moved,
    invalid_segment_size,
    rewind_outside_commit,
    mark_outside_objects,
    no_such_root_slot,
    publication_frozen
};
enum class SegmentRefusal { number_taken, invalid_size };
enum class HeapLockRefusal { held };
using InvalidPointer = store::Fault<PointerFault>;
using InvalidUse = store::Fault<UsageFault>;
using SegmentRefused = store::Fault<SegmentRefusal>;
using HeapLockRefused = store::Fault<HeapLockRefusal>;
enum class CommitState { open, published, abandoned };
enum class WriterLocking { for_life, on_demand };
enum class WriterHolding { held, not_held };
enum class Sealing { unsealed, sealed };

// Canonical descriptor address. Providers may copy these bytes but the
// segment/offset interpretation remains owned by generations.
class PublicationAddress {
    std::array<std::uint8_t, 8> bytes_{};

  public:
    static constexpr PublicationAddress from_bytes(std::array<std::uint8_t, 8> bytes) noexcept {
        PublicationAddress result;
        result.bytes_ = bytes;
        return result;
    }

    constexpr const auto &bytes() const noexcept {
        return bytes_;
    }

    constexpr bool is_null() const noexcept {
        for (auto byte : bytes_) {
            if (byte != 0) {
                return false;
            }
        }
        return true;
    }

    friend constexpr bool operator==(const PublicationAddress &,
                                     const PublicationAddress &) = default;
};

class Tier : public base::TypedNumber<Tier, std::uint16_t> {
    friend struct base::NumberAccess;

    explicit constexpr Tier(std::uint16_t value) : TypedNumber(value) {}

    static constexpr Tier from_representation(std::uint16_t value) noexcept {
        return Tier(value);
    }

  public:
    static constexpr Tier of(std::uint16_t value) noexcept {
        return Tier(value);
    }
};

namespace detail {
inline constexpr std::uint64_t offset_limit = std::uint64_t{1} << 48;
inline constexpr std::uint64_t first_object = 4096;
inline constexpr std::size_t root_count = 16;
using Word = base::Fixed<base::WireU64>;

template <class N> constexpr auto raw(N number) noexcept {
    return base::NumberAccess::raw(number);
}
} // namespace detail

class SegmentNumber : public base::TypedNumber<SegmentNumber, std::uint16_t> {
  public:
    static constexpr SegmentNumber control() noexcept {
        return SegmentNumber(0);
    }

    static constexpr SegmentNumber first() noexcept {
        return SegmentNumber(1);
    }

    static constexpr SegmentNumber at(std::uint16_t value) noexcept {
        return SegmentNumber(value);
    }

    constexpr SegmentNumber next() const {
        if (raw() == std::numeric_limits<std::uint16_t>::max()) {
            throw store::AllocationRefused(store::AllocationFault::no_room);
        }
        return SegmentNumber(static_cast<std::uint16_t>(raw() + 1));
    }

  private:
    friend struct base::NumberAccess;

    constexpr explicit SegmentNumber(std::uint16_t value) noexcept : TypedNumber(value) {}

    static constexpr SegmentNumber from_representation(std::uint16_t value) noexcept {
        return at(value);
    }
};

class GenerationNumber : public base::TypedNumber<GenerationNumber, std::uint64_t> {
  public:
    static constexpr GenerationNumber first() noexcept {
        return GenerationNumber(1);
    }

    constexpr GenerationNumber next() const {
        if (raw() == std::numeric_limits<std::uint64_t>::max()) {
            throw store::InvalidTransaction(store::TransactionFault::number_exhausted);
        }
        return GenerationNumber(raw() + 1);
    }

  private:
    friend struct base::NumberAccess;

    constexpr explicit GenerationNumber(std::uint64_t value) noexcept : TypedNumber(value) {}

    static constexpr GenerationNumber from_representation(std::uint64_t value) {
        if (value == 0) {
            throw base::Damaged(base::Damage::invalid_value);
        }
        return GenerationNumber(value);
    }
};

class SpaceIdentity : public base::TypedNumber<SpaceIdentity, std::uint64_t> {
  public:
    static SpaceIdentity fresh() {
        static std::atomic<std::uint64_t> next{1};
        auto value = next.load(std::memory_order_relaxed);
        for (;;) {
            if (value == std::numeric_limits<std::uint64_t>::max()) {
                throw store::AllocationRefused(store::AllocationFault::no_room);
            }
            if (next.compare_exchange_weak(value, value + 1, std::memory_order_relaxed)) {
                return SpaceIdentity(value);
            }
        }
    }

  private:
    constexpr explicit SpaceIdentity(std::uint64_t value) noexcept : TypedNumber(value) {}
};

class RootSlot : public base::TypedNumber<RootSlot, std::uint8_t> {
  public:
    static constexpr RootSlot at(std::uint8_t index) {
        if (index >= detail::root_count) {
            throw InvalidUse(UsageFault::no_such_root_slot);
        }
        return RootSlot(index);
    }

    static constexpr auto every() noexcept {
        return []<std::size_t... I>(std::index_sequence<I...>) {
            return std::array{RootSlot(static_cast<std::uint8_t>(I))...};
        }(std::make_index_sequence<detail::root_count>{});
    }

  private:
    constexpr explicit RootSlot(std::uint8_t value) noexcept : TypedNumber(value) {}
};

class SegmentSize : public base::TypedNumber<SegmentSize, std::uint64_t> {
  public:
    static constexpr base::ByteCount unit() noexcept {
        return base::ByteCount::kibibytes(64);
    }

    static constexpr SegmentSize smallest() noexcept {
        return SegmentSize(detail::raw(unit()));
    }

    static constexpr SegmentSize largest() noexcept {
        return SegmentSize(detail::offset_limit);
    }

    static constexpr SegmentSize standard() noexcept {
        return SegmentSize(detail::raw(base::ByteCount::mebibytes(4)));
    }

    static constexpr bool allows(base::ByteCount size) noexcept {
        return !size.is_zero() && size.is_multiple_of(unit()) &&
               detail::raw(size) <= detail::offset_limit;
    }

    static constexpr SegmentSize of(base::ByteCount size) {
        if (!allows(size)) {
            throw InvalidUse(UsageFault::invalid_segment_size);
        }
        return SegmentSize(detail::raw(size));
    }

    constexpr base::ByteCount bytes() const noexcept {
        return base::ByteCount::bytes(raw());
    }

  private:
    constexpr explicit SegmentSize(std::uint64_t value) noexcept : TypedNumber(value) {}
};

class AllocationMark {
    SegmentNumber segment_;
    base::ByteOffset offset_;

    constexpr AllocationMark(SegmentNumber segment, base::ByteOffset offset) noexcept
        : segment_(segment), offset_(offset) {}

  public:
    static constexpr AllocationMark start() noexcept {
        return {SegmentNumber::first(), base::ByteOffset::at(detail::first_object)};
    }

    static constexpr AllocationMark at(SegmentNumber segment, base::ByteOffset offset) {
        if (segment == SegmentNumber::control() || detail::raw(offset) < detail::first_object ||
            detail::raw(offset) > detail::offset_limit) {
            throw InvalidUse(UsageFault::mark_outside_objects);
        }
        return {segment, offset};
    }

    constexpr SegmentNumber segment() const noexcept {
        return segment_;
    }

    constexpr base::ByteOffset next_free() const noexcept {
        return offset_;
    }

    friend constexpr auto operator<=>(const AllocationMark &,
                                      const AllocationMark &) noexcept = default;
};

namespace detail {
// Private fixed-allocation prefix. No process address or allocator container is persisted.
struct AllocationHeader {
    Word kind{}, size{}, alignment{}, type{}, generation{}, valid{}, reserved1{}, reserved2{};
};

inline constexpr std::uint64_t allocation_kind = 0x67796c67616c6c31ULL;
static_assert(sizeof(AllocationHeader) == 64);
} // namespace detail
} // namespace gyldan::generations
