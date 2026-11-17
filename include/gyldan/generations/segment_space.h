#pragma once
#include <memory>
#include <span>
#include <optional>
#include <gyldan/generations/types.h>

namespace gyldan::generations {
class SegmentView {
    std::byte *base_ = nullptr;
    base::ByteOffset first_ = base::ByteOffset::at(detail::first_object);
    base::ByteOffset end_ = base::ByteOffset::zero();
    base::ByteCount capacity_ = base::ByteCount::zero();
    SegmentNumber number_ = SegmentNumber::control();
    Tier tier_ = Tier::of(0);
    Sealing sealing_ = Sealing::unsealed;
    std::optional<GenerationNumber> sealed_by_;

  public:
    static constexpr SegmentView unknown() noexcept {
        return {};
    }

    static constexpr SegmentView whole(std::byte *base, SegmentSize size) noexcept {
        SegmentView result;
        result.base_ = base;
        result.end_ = base::ByteOffset::at(detail::raw(size));
        result.capacity_ = size.bytes();
        return result;
    }

    static constexpr SegmentView bounded(std::byte *base, base::ByteOffset end) noexcept {
        SegmentView result;
        result.base_ = base;
        result.end_ = end;
        return result;
    }

    constexpr bool is_known() const noexcept {
        return base_ != nullptr;
    }

    constexpr SegmentView body_start(base::ByteOffset first) const noexcept {
        auto result = *this;
        result.first_ = first;
        return result;
    }

    constexpr SegmentView metadata(SegmentNumber number, Tier tier, SegmentSize capacity,
                                   Sealing sealing = Sealing::unsealed,
                                   std::optional<GenerationNumber> sealed_by = {}) const noexcept {
        auto result = *this;
        result.number_ = number;
        result.tier_ = tier;
        result.capacity_ = capacity.bytes();
        result.sealing_ = sealing;
        result.sealed_by_ = sealed_by;
        return result;
    }

    constexpr SegmentNumber number() const noexcept {
        return number_;
    }

    constexpr Tier tier() const noexcept {
        return tier_;
    }

    constexpr base::ByteCount capacity() const noexcept {
        return capacity_;
    }

    constexpr Sealing sealing() const noexcept {
        return sealing_;
    }

    constexpr std::optional<GenerationNumber> sealed_by() const noexcept {
        return sealed_by_;
    }

    constexpr std::byte *base() const noexcept {
        return base_;
    }

    constexpr base::ByteOffset first_object() const noexcept {
        return first_;
    }

    constexpr base::ByteOffset end() const noexcept {
        return end_;
    }

    constexpr std::byte *address(base::ByteOffset offset) const noexcept {
        return base_ + detail::raw(offset);
    }
};

// Exact retained extents, prepared before publication. Rollover alone does
// not freeze an extent. Providers must copy this borrowed span if retained.
struct FrozenExtent {
    SegmentNumber segment;
    base::ByteOffset used_end;
};

struct AllocationRequest {
    base::ByteCount bytes;
    base::Alignment alignment;
};
template <class Space>
concept SegmentSpace =
    requires(typename Space::context *context, SegmentNumber number, const void *address) {
        { Space::view(context, number) } -> std::same_as<SegmentView>;
        { Space::identity(context) } -> std::same_as<SpaceIdentity>;
        Space::locate(address);
    };
template <class Space>
concept WritableSpace = SegmentSpace<Space> && requires(typename Space::context *context,
                                                        SegmentNumber number, SegmentSize size) {
    { Space::create(context, number, size) } -> std::same_as<SegmentView>;
};
template <class Space>
concept DatabaseSpace = WritableSpace<Space> &&
                        requires(typename Space::context *context) { Space::publication(context); };
template <class Space>
concept SealingProvider =
    DatabaseSpace<Space> && requires(typename Space::context *context, GenerationNumber generation,
                                     AllocationMark mark, std::span<const FrozenExtent> extents) {
        { Space::prepare_publication(context, generation, mark, extents) } -> std::same_as<void>;
        { Space::publication_succeeded(context) } noexcept -> std::same_as<void>;
        { Space::abandon_publication(context) } noexcept -> std::same_as<void>;
    };
template <class Lock>
concept WriterExclusion = std::destructible<Lock>;
template <class Lock>
concept NamedExclusion = WriterExclusion<Lock> && requires { typename Lock::name_type; } &&
                         std::constructible_from<Lock, const typename Lock::name_type &>;
} // namespace gyldan::generations
