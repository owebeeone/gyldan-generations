#pragma once
#include <array>
#include <cstring>
#include <memory>
#include <gyldan/generations/allocation.h>
#include <gyldan/generations/heap_segments.h>
#include <gyldan/generations/checkpoint.h>

namespace gyldan::generations {

namespace detail {
template <class T, class Space, Checking Check>
void below_mark(SegmentPtr<T, Space, Check> pointer, base::ByteCount size, AllocationMark mark) {
    if (pointer.is_null() || pointer.segment() == SegmentNumber::control()) {
        return;
    }
    if (pointer.segment() < mark.segment()) {
        return;
    }
    if (pointer.segment() == mark.segment() && raw(pointer.offset()) <= raw(mark.next_free()) &&
        raw(size) <= raw(mark.next_free()) - raw(pointer.offset())) {
        return;
    }
    throw InvalidPointer(PointerFault::beyond_generation);
}
} // namespace detail

template <DatabaseSpace Space, Checking Check = default_check> class Snapshot {
    std::shared_ptr<typename Space::context> pin_;
    SegmentPtr<GenerationDescriptor, Space, Check> descriptor_;
    GenerationNumber number_;
    AllocationMark mark_;
    SegmentPtr<GenerationDescriptor, Space, Check> previous_;
    RootValues<Space, Check> roots_;

    Snapshot(std::shared_ptr<typename Space::context> pin,
             SegmentPtr<GenerationDescriptor, Space, Check> at,
             const GenerationDescriptor &descriptor)
        : pin_(std::move(pin)), descriptor_(at), number_(descriptor.number()),
          mark_(descriptor.mark()),
          previous_(descriptor.template previous<Space, Check>(pin_.get())),
          roots_(descriptor.template roots<Space, Check>(pin_.get())) {
        if (at.segment() != SegmentNumber::control()) {
            if (at.segment() > mark_.segment() ||
                (at.segment() == mark_.segment() &&
                 (detail::raw(at.offset()) > detail::raw(mark_.next_free()) ||
                  sizeof(GenerationDescriptor) >
                      detail::raw(mark_.next_free()) - detail::raw(at.offset())))) {
                throw base::Damaged(base::Damage::invalid_value);
            }
        }
    }

  public:
    static Snapshot latest(const Space &space) {
        auto pin = space.pin();
        if constexpr (requires { Space::check_current(pin.get()); }) {
            Space::check_current(pin.get());
        }
        auto result = candidate(space);
        if constexpr (requires { Space::check_current(pin.get()); }) {
            Space::check_current(pin.get());
        }
        return result;
    }

    // Owner-only capture during reconstruction; does not grant current readiness.
    static Snapshot candidate(const Space &space) {
        auto pin = space.pin();
        const auto word =
            detail::wire(Space::publication(pin.get()).load(std::memory_order_acquire));
        if (word == 0) {
            throw base::Damaged(base::Damage::missing);
        }
        return from_pin(std::move(pin),
                        detail::PointerAccess::make<GenerationDescriptor, Space, Check>(
                            space.context_handle(), word));
    }

    static Snapshot of(const Space &space,
                       SegmentPtr<GenerationDescriptor, Space, Check> descriptor) {
        return from_pin(space.pin(), descriptor);
    }

    static Snapshot prepared(const Space &space,
                             SegmentPtr<GenerationDescriptor, Space, Check> descriptor) {
        return read_pin(space.pin(), descriptor, false);
    }

    static Snapshot from_checkpoint(const Space &space, const Checkpoint &checkpoint) {
        if (detail::raw(checkpoint.allocation_mark().next_free()) >
            detail::raw(Space::capacity(space.context_handle()))) {
            throw base::Damaged(base::Damage::invalid_value);
        }
        std::uint64_t word = 0;
        const auto address = checkpoint.address();
        for (auto byte : address.bytes()) {
            word = (word << 8) | byte;
        }
        return Snapshot(space.pin(),
                        detail::PointerAccess::make<GenerationDescriptor, Space, Check>(
                            space.context_handle(), word),
                        checkpoint.descriptor_);
    }

    static Snapshot at_address(const Space &space, PublicationAddress address) {
        std::uint64_t word = 0;
        for (auto byte : address.bytes()) {
            word = (word << 8) | byte;
        }
        return from_pin(space.pin(),
                        detail::PointerAccess::make<GenerationDescriptor, Space, Check>(
                            space.context_handle(), word));
    }

    static Snapshot from_pin(std::shared_ptr<typename Space::context> pin,
                             SegmentPtr<GenerationDescriptor, Space, Check> descriptor) {
        return read_pin(std::move(pin), descriptor, true);
    }

  private:
    static Snapshot read_pin(std::shared_ptr<typename Space::context> pin,
                             SegmentPtr<GenerationDescriptor, Space, Check> descriptor,
                             bool observe) {
        if (descriptor.is_null()) {
            throw base::Damaged(base::Damage::missing);
        }
        if (detail::PointerAccess::context(descriptor) != pin.get()) {
            throw base::Damaged(base::Damage::invalid_value);
        }
        // Provider view exceptions propagate unchanged. Validate bytes regardless of pointer
        // policy.
        auto view = Space::view(pin.get(), descriptor.segment());
        if (!view.is_known()) {
            throw base::Damaged(base::Damage::invalid_value);
        }
        const auto offset = detail::raw(descriptor.offset());
        const auto end = detail::raw(view.end());
        if (offset < detail::raw(view.first_object()) || offset > end ||
            sizeof(GenerationDescriptor) > end - offset ||
            offset % alignof(GenerationDescriptor) != 0) {
            throw base::Damaged(base::Damage::invalid_value);
        }
        static_assert(std::is_trivially_copyable_v<GenerationDescriptor>);
        GenerationDescriptor decoded;
        std::memcpy(&decoded, view.address(descriptor.offset()), sizeof(decoded));
        Snapshot result(std::move(pin), descriptor, decoded);
        if constexpr (requires {
                          Space::observe_snapshot(result.context_handle(),
                                                  result.allocation_mark());
                      }) {
            static_assert(noexcept(
                Space::observe_snapshot(result.context_handle(), result.allocation_mark())));
            if (observe) {
                Space::observe_snapshot(result.context_handle(), result.allocation_mark());
            }
        }
        return result;
    }

  public:
    PublicationAddress address() const noexcept {
        std::array<std::uint8_t, 8> bytes{};
        auto word = detail::PointerAccess::word(descriptor_);
        for (std::size_t i = bytes.size(); i != 0; --i) {
            bytes[i - 1] = static_cast<std::uint8_t>(word & 255);
            word >>= 8;
        }
        return PublicationAddress::from_bytes(bytes);
    }

    Checkpoint checkpoint() const noexcept {
        GenerationDescriptor descriptor;
        descriptor.initialize(number_, previous_, mark_, roots_);
        return Checkpoint(address(), descriptor);
    }

    auto descriptor() const noexcept {
        return descriptor_;
    }

    auto previous() const noexcept {
        return previous_;
    }

    GenerationNumber generation() const noexcept {
        return number_;
    }

    AllocationMark allocation_mark() const noexcept {
        return mark_;
    }

    const auto &roots() const noexcept {
        return roots_;
    }

    auto pin() const noexcept {
        return pin_;
    }

    auto context_handle() const noexcept {
        return pin_.get();
    }

    template <class T = std::byte> auto root(RootSlot slot) const noexcept {
        return roots_.at(slot).template as<T>();
    }

    template <class T> const T *resolve(SegmentPtr<T, Space, Check> pointer) const {
        if constexpr (Check == Checking::checked) {
            if (!pointer.is_null() && detail::PointerAccess::context(pointer) != pin_.get()) {
                throw InvalidPointer(PointerFault::other_space);
            }
            detail::below_mark(pointer, base::ByteCount::of<T>(), mark_);
        }
        return pointer.get();
    }
};
} // namespace gyldan::generations

namespace gyldan::base {
template <class Space, generations::Checking Check>
struct holds_no_address<generations::RootValues<Space, Check>> : std::false_type {};

template <class Space, generations::Checking Check>
struct holds_no_address<generations::Snapshot<Space, Check>> : std::false_type {};
} // namespace gyldan::base
