#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>

namespace gyldan::generations::detail {
// Bounded seven-digit address-page lookup. Registration may allocate; following
// pointers never does. Concurrent registrations use CAS; leaves are retained.
template <class Value> class AddressTable {
    struct Node {
        std::array<std::atomic<Node *>, 256> children{};
        std::array<std::atomic<Value *>, 256> values{};

        ~Node() {
            for (auto &child : children) {
                delete child.load(std::memory_order_relaxed);
            }
        }
    };

    Node root_;

  public:
    void prepare(std::uintptr_t page) {
        Node *node = &root_;
        for (unsigned shift = 48; shift != 0; shift -= 8) {
            auto &link = node->children[static_cast<std::size_t>((page >> shift) & 255)];
            Node *next = link.load(std::memory_order_acquire);
            if (next == nullptr) {
                auto candidate = std::make_unique<Node>();
                next = nullptr;
                if (link.compare_exchange_strong(next, candidate.get(),
                                                 std::memory_order_acq_rel)) {
                    next = candidate.release();
                }
            }
            node = next;
        }
    }

    void install(std::uintptr_t page, Value *value) noexcept {
        Node *node = &root_;
        for (unsigned shift = 48; shift != 0; shift -= 8) {
            node = node->children[static_cast<std::size_t>((page >> shift) & 255)].load(
                std::memory_order_acquire);
        }
        node->values[static_cast<std::size_t>(page & 255)].store(value, std::memory_order_release);
    }

    Value *find(std::uintptr_t page) const noexcept {
        const Node *node = &root_;
        for (unsigned shift = 48; shift != 0; shift -= 8) {
            node = node->children[static_cast<std::size_t>((page >> shift) & 255)].load(
                std::memory_order_acquire);
            if (node == nullptr) {
                return nullptr;
            }
        }
        return node->values[static_cast<std::size_t>(page & 255)].load(std::memory_order_acquire);
    }
};
} // namespace gyldan::generations::detail
