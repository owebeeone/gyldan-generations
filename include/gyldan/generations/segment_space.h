#pragma once
#include <memory>
#include <gyldan/generations/types.h>

namespace gyldan::generations {
class SegmentView {
    std::byte* base_ = nullptr;
    base::ByteOffset first_ = base::ByteOffset::at(detail::first_object);
    base::ByteOffset end_ = base::ByteOffset::zero();
public:
    static constexpr SegmentView unknown() noexcept { return {}; }
    static constexpr SegmentView whole(std::byte* base, SegmentSize size) noexcept {
        SegmentView result;
        result.base_ = base;
        result.end_ = base::ByteOffset::at(detail::raw(size));
        return result;
    }
    constexpr bool is_known() const noexcept { return base_ != nullptr; }
    constexpr std::byte* base() const noexcept { return base_; }
    constexpr base::ByteOffset first_object() const noexcept { return first_; }
    constexpr base::ByteOffset end() const noexcept { return end_; }
    constexpr std::byte* address(base::ByteOffset offset) const noexcept { return base_ + detail::raw(offset); }
};
template<class Space> concept SegmentSpace = requires(typename Space::context* context, SegmentNumber number, const void* address) {
    { Space::view(context, number) } -> std::same_as<SegmentView>;
    { Space::identity(context) } -> std::same_as<SpaceIdentity>;
    Space::locate(address);
};
template<class Space> concept WritableSpace = SegmentSpace<Space> && requires(
    typename Space::context* context, SegmentNumber number, SegmentSize size) {
    { Space::create(context, number, size) } -> std::same_as<SegmentView>;
};
template<class Space> concept DatabaseSpace = WritableSpace<Space> && requires(typename Space::context* context) {
    Space::publication(context);
};
template<class Lock> concept WriterExclusion = std::destructible<Lock>;
template<class Lock> concept NamedExclusion = WriterExclusion<Lock> && requires { typename Lock::name_type; } &&
    std::constructible_from<Lock, const typename Lock::name_type&>;
} // namespace gyldan::generations
