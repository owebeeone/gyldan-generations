#pragma once
#include <array>
#include <cstring>
#include <gyldan/base/crc32c.h>
#include <gyldan/generations/descriptor.h>

namespace gyldan::generations {
template <DatabaseSpace Space, Checking Check> class Snapshot;

// Context-free snapshot metadata. A provider must validate the owning
// certificate/journal relationship before binding this value to a space.
class Checkpoint {
    template <DatabaseSpace Space, Checking Check> friend class Snapshot;
    PublicationAddress address_;
    GenerationDescriptor descriptor_;
    static constexpr std::uint64_t signature = 0x67796c63686b3031ULL;
    static constexpr std::size_t byte_count = 192;

    Checkpoint(PublicationAddress address, GenerationDescriptor descriptor) noexcept
        : address_(address), descriptor_(descriptor) {}

    static std::uint64_t word(base::ByteView bytes) noexcept {
        std::uint64_t result = 0;
        for (auto byte : bytes) {
            result = (result << 8) | byte;
        }
        return result;
    }

    static void put(std::span<std::uint8_t> bytes, std::uint64_t value) noexcept {
        for (std::size_t i = bytes.size(); i != 0; --i) {
            bytes[i - 1] = static_cast<std::uint8_t>(value & 255);
            value >>= 8;
        }
    }

    static void pointer(std::uint64_t value, bool nullable, AllocationMark mark,
                        base::ByteCount size) {
        if (value == 0 && nullable) {
            return;
        }
        const auto offset = value & (detail::offset_limit - 1);
        const auto segment = static_cast<std::uint16_t>(value >> 48);
        if (value == 0 || offset < detail::first_object || offset % 8 != 0) {
            throw base::Damaged(base::Damage::invalid_value);
        }
        if (segment != 0 && (segment > detail::raw(mark.segment()) ||
                             (segment == detail::raw(mark.segment()) &&
                              (offset > detail::raw(mark.next_free()) ||
                               detail::raw(size) > detail::raw(mark.next_free()) - offset)))) {
            throw base::Damaged(base::Damage::invalid_value);
        }
    }

  public:
    static constexpr base::ByteCount encoded_size() noexcept {
        return base::ByteCount::bytes(byte_count);
    }

    std::array<std::uint8_t, byte_count> encode() const noexcept {
        std::array<std::uint8_t, byte_count> bytes{};
        put(std::span(bytes).first(8), signature);
        std::copy(address_.bytes().begin(), address_.bytes().end(), bytes.begin() + 8);
        static_assert(sizeof(GenerationDescriptor) == 168 &&
                      std::is_trivially_copyable_v<GenerationDescriptor>);
        std::memcpy(bytes.data() + 16, &descriptor_, sizeof(descriptor_));
        put(std::span(bytes).subspan(184, 4),
            base::NumberAccess::raw(base::Crc32c::of(base::ByteView(bytes).first(184))));
        return bytes;
    }

    static Checkpoint decode(base::ByteView bytes) {
        if (bytes.size() < byte_count) {
            throw base::Damaged(base::Damage::cut_short);
        }
        if (bytes.size() > byte_count) {
            throw base::Damaged(base::Damage::trailing_bytes);
        }
        if (word(bytes.first(8)) != signature) {
            throw base::Damaged(base::Damage::unknown_kind);
        }
        if (word(bytes.subspan(184, 4)) !=
            base::NumberAccess::raw(base::Crc32c::of(bytes.first(184)))) {
            throw base::Damaged(base::Damage::checksum_mismatch);
        }
        if (word(bytes.subspan(188, 4)) != 0) {
            throw base::Damaged(base::Damage::not_canonical);
        }
        std::array<std::uint8_t, 8> address{};
        std::copy_n(bytes.begin() + 8, 8, address.begin());
        GenerationDescriptor descriptor;
        std::memcpy(&descriptor, bytes.data() + 16, sizeof(descriptor));
        static_cast<void>(descriptor.number());
        const auto mark = descriptor.mark();
        const auto at = word(address);
        pointer(at, false, mark, base::ByteCount::of<GenerationDescriptor>());
        const auto previous = descriptor.previous_.value();
        pointer(previous, true, mark, base::ByteCount::of<GenerationDescriptor>());
        if (previous != 0 && previous >= at) {
            throw base::Damaged(base::Damage::inconsistent);
        }
        for (const auto &root : descriptor.roots_) {
            pointer(root.value(), true, mark, base::ByteCount::bytes(1));
        }
        return Checkpoint(PublicationAddress::from_bytes(address), descriptor);
    }

    PublicationAddress address() const noexcept {
        return address_;
    }

    GenerationNumber generation() const noexcept {
        return descriptor_.number();
    }

    AllocationMark allocation_mark() const noexcept {
        return descriptor_.mark();
    }

    friend bool operator==(const Checkpoint &left, const Checkpoint &right) noexcept {
        return left.address_ == right.address_ && std::memcmp(&left.descriptor_, &right.descriptor_,
                                                              sizeof(GenerationDescriptor)) == 0;
    }
};
} // namespace gyldan::generations
