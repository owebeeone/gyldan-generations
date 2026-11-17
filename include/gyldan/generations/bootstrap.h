#pragma once
#include <span>
#include <cstring>
#include <gyldan/generations/descriptor.h>

namespace gyldan::generations {
// Builds the first descriptor in a private, writable image, before naming.
// Pointer/publication encoding remains owned by generations.
template <DatabaseSpace Space>
void initialize_database_image(
    std::span<std::byte> image, std::span<std::byte> publication,
    base::ByteOffset first = base::ByteOffset::at(detail::first_object)) {
    const auto offset = detail::raw(first) + sizeof(detail::AllocationHeader);
    if (image.size() < offset + sizeof(GenerationDescriptor) ||
        publication.size() != sizeof(std::uint64_t)) {
        throw InvalidUse(UsageFault::invalid_segment_size);
    }
    detail::AllocationHeader header{};
    header.kind = detail::allocation_kind;
    header.size = std::uint64_t{sizeof(GenerationDescriptor)};
    header.alignment = std::uint64_t{8};
    header.generation = std::uint64_t{1};
    header.valid = std::uint64_t{1};
    GenerationDescriptor descriptor;
    descriptor.initialize(GenerationNumber::first(),
                          SegmentPtr<GenerationDescriptor, Space>::null(), AllocationMark::start(),
                          RootValues<Space>{});
    std::memcpy(image.data() + detail::raw(first), &header, sizeof(header));
    std::memcpy(image.data() + offset, &descriptor, sizeof(descriptor));
    const auto encoded = detail::wire(offset);
    std::memcpy(publication.data(), &encoded, sizeof(encoded));
}
} // namespace gyldan::generations
