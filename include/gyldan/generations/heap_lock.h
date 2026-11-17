#pragma once
#include <atomic>
#include <memory>
#include <gyldan/generations/types.h>

namespace gyldan::generations {
class HeapLock {
  public:
    class Name {
        friend class HeapLock;
        std::shared_ptr<std::atomic_flag> held_ = std::make_shared<std::atomic_flag>();
    };

    using name_type = Name;

    explicit HeapLock(const Name &name) : held_(name.held_) {
        if (held_->test_and_set(std::memory_order_acquire)) {
            throw HeapLockRefused(HeapLockRefusal::held);
        }
    }

    HeapLock(const HeapLock &) = delete;
    HeapLock &operator=(const HeapLock &) = delete;

    ~HeapLock() {
        held_->clear(std::memory_order_release);
    }

  private:
    std::shared_ptr<std::atomic_flag> held_;
};
} // namespace gyldan::generations
