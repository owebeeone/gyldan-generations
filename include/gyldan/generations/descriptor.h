#pragma once
#include <array>
#include <gyldan/generations/segment_pointer.h>

namespace gyldan::generations {
template <SegmentSpace Space, Checking Check = default_check> class RootValues {
    std::array<SegmentPtr<std::byte, Space, Check>, detail::root_count> values_{};

  public:
    auto at(RootSlot slot) const noexcept {
        return values_[detail::raw(slot)];
    }

    template <class T> void set(RootSlot slot, SegmentPtr<T, Space, Check> value) noexcept {
        values_[detail::raw(slot)] = value.template as<std::byte>();
    }

    friend bool operator==(const RootValues &, const RootValues &) = default;
};

class GenerationDescriptor {
    friend class Checkpoint;
    detail::Word kind_{}, number_{}, previous_{}, mark_segment_{}, mark_offset_{};
    std::array<detail::Word, detail::root_count> roots_{};
    static constexpr std::uint64_t kind_value = 0x67796c6767656e31ULL;

  public:
    template <class Space, Checking Check>
    void initialize(GenerationNumber number,
                    SegmentPtr<GenerationDescriptor, Space, Check> previous, AllocationMark mark,
                    const RootValues<Space, Check> &roots) noexcept {
        kind_ = kind_value;
        number_ = detail::raw(number);
        previous_ = detail::PointerAccess::word(previous);
        mark_segment_ = detail::raw(mark.segment());
        mark_offset_ = detail::raw(mark.next_free());
        for (auto slot : RootSlot::every()) {
            roots_[detail::raw(slot)] = detail::PointerAccess::word(roots.at(slot));
        }
    }

    GenerationNumber number() const {
        if (kind_.value() != kind_value) {
            throw base::Damaged(base::Damage::unknown_kind);
        }
        if (number_.value() == 0 || ((number_.value() == detail::raw(GenerationNumber::first())) !=
                                     (previous_.value() == 0))) {
            throw base::Damaged(base::Damage::unknown_kind);
        }
        return base::NumberAccess::make<GenerationNumber>(number_.value());
    }

    AllocationMark mark() const {
        if (mark_segment_.value() == 0 ||
            mark_segment_.value() > std::numeric_limits<std::uint16_t>::max()) {
            throw base::Damaged(base::Damage::invalid_value);
        }
        try {
            return AllocationMark::at(
                SegmentNumber::at(static_cast<std::uint16_t>(mark_segment_.value())),
                base::ByteOffset::at(mark_offset_.value()));
        } catch (const InvalidUse &) {
            throw base::Damaged(base::Damage::invalid_value);
        }
    }

    template <class Space, Checking Check>
    auto previous(typename Space::context *space) const noexcept {
        return detail::PointerAccess::make<GenerationDescriptor, Space, Check>(space,
                                                                               previous_.value());
    }

    template <class Space, Checking Check>
    RootValues<Space, Check> roots(typename Space::context *space) const noexcept {
        RootValues<Space, Check> result;
        for (auto slot : RootSlot::every()) {
            result.set(slot, detail::PointerAccess::make<std::byte, Space, Check>(
                                 space, roots_[detail::raw(slot)].value()));
        }
        return result;
    }
};

static_assert(sizeof(GenerationDescriptor) == 168 && base::StoreObject<GenerationDescriptor>);

} // namespace gyldan::generations
