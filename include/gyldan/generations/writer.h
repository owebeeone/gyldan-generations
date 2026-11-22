#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <vector>
#include <gyldan/generations/generation.h>
#include <gyldan/generations/heap_lock.h>

namespace gyldan::generations {
namespace detail {
template <class Lock> struct LockName {
    struct type {};
};

template <class Lock>
    requires requires { typename Lock::name_type; }
struct LockName<Lock> {
    using type = typename Lock::name_type;
};

template <class Space, Checking Check> struct CommitData {
    Space space;
    Snapshot<Space, Check> base;
    BumpAllocator<Space, Check> allocator;
    RootValues<Space, Check> roots;
    std::atomic<CommitState> life{CommitState::open};
    std::uint64_t revision = 0;
    bool frozen = false;
    std::vector<FrozenExtent> frozen_extents;
    std::vector<UsedExtent> retained_extents;
    SegmentPtr<GenerationDescriptor, Space, Check> candidate;
    std::optional<Snapshot<Space, Check>> prepared_snapshot;

    CommitData(Space selected, Snapshot<Space, Check> previous, SegmentSize capacity)
        : space(std::move(selected)), base(std::move(previous)),
          allocator(space, base.allocation_mark(), capacity), roots(base.roots()) {}

    GenerationNumber generation() const {
        return base.generation().next();
    }

    void require_open() const {
        if (life.load(std::memory_order_acquire) != CommitState::open) {
            throw InvalidUse(UsageFault::commit_not_open);
        }
    }

    void require_mutable() const {
        require_open();
        if (frozen) {
            throw InvalidUse(UsageFault::publication_frozen);
        }
    }
};
} // namespace detail

template <DatabaseSpace Space = HeapSegments, WriterExclusion Lock = HeapLock,
          Checking Check = default_check>
class Writer {
    static constexpr bool checkpointing =
        requires(typename Space::context *context, const Checkpoint &before,
                 const Checkpoint &after, std::span<const UsedExtent> used) {
            Space::prepare_checkpoint(context, before, after, used);
        };
    static_assert(!checkpointing || CheckpointProvider<Space>);
    Space space_;
    SegmentSize capacity_;
    WriterLocking locking_ = WriterLocking::for_life;
    std::optional<typename detail::LockName<Lock>::type> name_;
    std::unique_ptr<Lock> acquired_;
    Lock *borrowed_ = nullptr;
    std::weak_ptr<detail::CommitData<Space, Check>> active_;

    bool has_open() const noexcept {
        auto active = active_.lock();
        return active && active->life.load(std::memory_order_acquire) == CommitState::open;
    }

    void check_configuration() const {
        if (Space::capacity(space_.context_handle()) != capacity_) {
            throw InvalidUse(UsageFault::invalid_segment_size);
        }
    }

  public:
    class Commit {
        friend class Writer;
        std::shared_ptr<detail::CommitData<Space, Check>> data_;

        explicit Commit(std::shared_ptr<detail::CommitData<Space, Check>> data) noexcept
            : data_(std::move(data)) {}

      public:
        Commit(const Commit &) = delete;
        Commit &operator=(const Commit &) = delete;

        Commit(Commit &&other) noexcept : data_(std::move(other.data_)) {}

        Commit &operator=(Commit &&) = delete;

        ~Commit() {
            if (data_ && state() == CommitState::open) {
                abandon();
            }
        }

        const std::shared_ptr<detail::CommitData<Space, Check>> &context() const noexcept {
            return data_;
        }

        CommitState state() const noexcept {
            return data_->life.load(std::memory_order_acquire);
        }

        const Snapshot<Space, Check> &base() const noexcept {
            return data_->base;
        }

        GenerationNumber generation() const {
            return data_->generation();
        }

        GenerationNumber checked_generation() const {
            data_->require_open();
            return data_->generation();
        }

        AllocationMark mark() const noexcept {
            return data_->allocator.mark();
        }

        const auto &used_ends() const noexcept {
            return data_->allocator.used_ends();
        }

        const Snapshot<Space, Check> &publication_result() const noexcept {
            return *data_->prepared_snapshot;
        }

        Allocation<std::byte, Space, Check> allocate(base::ByteCount bytes,
                                                     base::Alignment alignment) {
            data_->require_mutable();
            return data_->allocator.allocate(bytes, alignment, generation());
        }

        template <class T, class... Args> Allocation<T, Space, Check> create(Args &&...args) {
            static_assert(base::StoreObject<T>);
            auto allocated = allocate(base::ByteCount::of<T>(), base::Alignment::of<T>());
            T *object = std::construct_at(reinterpret_cast<T *>(allocated.address),
                                          std::forward<Args>(args)...);
            return {allocated.pointer.template as<T>(), object};
        }

        template <class T = std::byte> auto root(RootSlot slot) const noexcept {
            return data_->roots.at(slot).template as<T>();
        }

        template <class T> void set_root(RootSlot slot, SegmentPtr<T, Space, Check> pointer) {
            data_->require_mutable();
            if (!pointer.is_null()) {
                if (detail::PointerAccess::context(pointer) != data_->space.context_handle()) {
                    throw InvalidPointer(PointerFault::other_space);
                }
                detail::PointerAccess::validate(pointer, base::ByteCount::of<T>(),
                                                base::Alignment::of<T>());
                detail::below_mark(pointer, base::ByteCount::of<T>(), mark());
            }
            data_->roots.set(slot, pointer);
        }

        template <class T> const T *read(SegmentPtr<T, Space, Check> pointer) const {
            data_->require_open();
            if constexpr (Check == Checking::checked) {
                if (!pointer.is_null() &&
                    detail::PointerAccess::context(pointer) != data_->space.context_handle()) {
                    throw InvalidPointer(PointerFault::other_space);
                }
                detail::below_mark(pointer, base::ByteCount::of<T>(), mark());
            }
            return pointer.get();
        }

        template <class T> T *write(SegmentPtr<T, Space, Check> pointer) {
            data_->require_mutable();
            if constexpr (Check == Checking::checked) {
                if (!pointer.is_null() &&
                    (pointer.segment() == SegmentNumber::control() ||
                     pointer.segment() < data_->allocator.floor().segment() ||
                     (pointer.segment() == data_->allocator.floor().segment() &&
                      pointer.offset() < data_->allocator.floor().next_free()))) {
                    throw InvalidPointer(PointerFault::published);
                }
            }
            return const_cast<T *>(read(pointer));
        }

        void rewind(AllocationMark to) {
            data_->require_mutable();
            data_->allocator.rewind(to);
            ++data_->revision;
        }

        template <class BeforeVisible> GenerationNumber publish(BeforeVisible &&hook) {
            data_->require_open();
            auto *space = data_->space.context_handle();
            auto &&publication = Space::publication(space);
            if (detail::wire(publication.load(std::memory_order_acquire)) !=
                detail::PointerAccess::word(data_->base.descriptor())) {
                throw InvalidUse(UsageFault::publication_moved);
            }
            if (!data_->frozen) {
                for (auto slot : RootSlot::every()) {
                    const auto pointer = root(slot);
                    if (!pointer.is_null()) {
                        detail::PointerAccess::validate(pointer, base::ByteCount::bytes(1),
                                                        base::Alignment::word());
                        detail::below_mark(pointer, base::ByteCount::bytes(1), mark());
                        auto *allocation =
                            Space::allocation_at(space, pointer.segment(), pointer.offset());
                        if (allocation != nullptr) {
                            const auto payload = reinterpret_cast<std::uintptr_t>(allocation) +
                                                 sizeof(detail::AllocationHeader);
                            const auto base_address = reinterpret_cast<std::uintptr_t>(
                                Space::view(space, pointer.segment()).base());
                            detail::below_mark(
                                detail::PointerAccess::make<std::byte, Space, Check>(
                                    space, (std::uint64_t{detail::raw(pointer.segment())} << 48) |
                                               (payload - base_address)),
                                base::ByteCount::bytes(allocation->size.value()), mark());
                        }
                    }
                }
                // Reserve before allocating the one candidate descriptor. A
                // metadata failure must not leave a second descriptor on retry.
                data_->frozen_extents.reserve(used_ends().size() + 1);
                if constexpr (checkpointing) {
                    data_->retained_extents.reserve(used_ends().size() + 1);
                }
                auto allocated = data_->allocator.allocate(
                    base::ByteCount::of<GenerationDescriptor>(),
                    base::Alignment::of<GenerationDescriptor>(), generation());
                auto *descriptor =
                    std::construct_at(reinterpret_cast<GenerationDescriptor *>(allocated.address));
                descriptor->initialize(generation(), data_->base.descriptor(), mark(),
                                       data_->roots);
                data_->candidate = allocated.pointer.template as<GenerationDescriptor>();
                data_->frozen_extents.clear();
                data_->retained_extents.clear();
                for (const auto &[segment, end] : used_ends()) {
                    if constexpr (checkpointing) {
                        data_->retained_extents.push_back({segment, end});
                    }
                    if (segment < mark().segment()) {
                        data_->frozen_extents.push_back({segment, end});
                    }
                }
                data_->frozen = true;
            }
            if (!data_->prepared_snapshot) {
                data_->prepared_snapshot.emplace(
                    Snapshot<Space, Check>::prepared(data_->space, data_->candidate));
            }
            if constexpr (checkpointing) {
                Space::prepare_checkpoint(space, data_->base.checkpoint(),
                                          data_->prepared_snapshot->checkpoint(),
                                          std::span<const UsedExtent>(data_->retained_extents));
            }
            if constexpr (requires {
                              Space::prepare_head(space, data_->prepared_snapshot->address(),
                                                  generation());
                          }) {
                Space::prepare_head(space, data_->prepared_snapshot->address(), generation());
            }
            // Any provider must complete fallible revocation before this hook.
            // Heap has no OS protection to revoke. Sealing dispatch is deferred.
            if constexpr (requires {
                              Space::prepare_publication(
                                  space, generation(), mark(),
                                  std::span<const FrozenExtent>(data_->frozen_extents));
                          }) {
                Space::prepare_publication(space, generation(), mark(),
                                           std::span<const FrozenExtent>(data_->frozen_extents));
            } else if constexpr (requires { Space::prepare_publication(space); }) {
                Space::prepare_publication(space);
            }
            if (detail::wire(publication.load(std::memory_order_acquire)) !=
                detail::PointerAccess::word(data_->base.descriptor())) {
                throw InvalidUse(UsageFault::publication_moved);
            }
            std::invoke(std::forward<BeforeVisible>(hook));
            publication.store(detail::wire(detail::PointerAccess::word(data_->candidate)),
                              std::memory_order_release);
            if constexpr (requires { Space::publication_succeeded(space); }) {
                static_assert(noexcept(Space::publication_succeeded(space)));
                Space::publication_succeeded(space);
            }
            data_->life.store(CommitState::published, std::memory_order_release);
            return generation();
        }

        GenerationNumber publish() {
            return publish([] {});
        }

        void abandon() {
            data_->require_open();
            if constexpr (requires { Space::abandon_publication(data_->space.context_handle()); }) {
                static_assert(noexcept(Space::abandon_publication(data_->space.context_handle())));
                Space::abandon_publication(data_->space.context_handle());
            }
            data_->life.store(CommitState::abandoned, std::memory_order_release);
        }
    };

  private:
    Commit start_snapshot(Snapshot<Space, Check> previous) {
        if constexpr (requires {
                          Space::begin_write(space_.context_handle(), previous.allocation_mark());
                      }) {
            Space::begin_write(space_.context_handle(), previous.allocation_mark());
        }
        auto data = std::make_shared<detail::CommitData<Space, Check>>(space_, std::move(previous),
                                                                       capacity_);
        static_cast<void>(data->generation());
        if constexpr (requires {
                          Space::begin_generation(space_.context_handle(), data->base.checkpoint());
                      }) {
            Space::begin_generation(space_.context_handle(), data->base.checkpoint());
        }
        active_ = data;
        return Commit(std::move(data));
    }

  public:
    Writer(Space space, const typename detail::LockName<Lock>::type &name,
           SegmentSize capacity = SegmentSize::standard(),
           WriterLocking locking = WriterLocking::for_life)
        requires NamedExclusion<Lock>
        : space_(std::move(space)), capacity_(capacity), locking_(locking), name_(name) {
        check_configuration();
        if (locking_ == WriterLocking::for_life) {
            acquired_ = std::make_unique<Lock>(name);
        }
    }

    Writer(Space space, Lock &held, SegmentSize capacity = SegmentSize::standard())
        : space_(std::move(space)), capacity_(capacity), borrowed_(&held) {
        check_configuration();
    }

    Writer(const Writer &) = delete;
    Writer &operator=(const Writer &) = delete;

    ~Writer() {
        auto active = active_.lock();
        if (active && active->life.load(std::memory_order_acquire) == CommitState::open) {
            if constexpr (requires {
                              Space::abandon_publication(active->space.context_handle());
                          }) {
                static_assert(noexcept(Space::abandon_publication(active->space.context_handle())));
                Space::abandon_publication(active->space.context_handle());
            }
            active->life.store(CommitState::abandoned, std::memory_order_release);
        }
    }

    Snapshot<Space, Check> latest() const {
        return Snapshot<Space, Check>::latest(space_);
    }

    WriterHolding holding() const noexcept {
        return acquired_ || borrowed_ ? WriterHolding::held : WriterHolding::not_held;
    }

    void hold()
        requires NamedExclusion<Lock>
    {
        if (locking_ == WriterLocking::for_life) {
            throw InvalidUse(UsageFault::lock_held_for_life);
        }
        if (acquired_) {
            throw InvalidUse(UsageFault::lock_already_held);
        }
        acquired_ = std::make_unique<Lock>(*name_);
    }

    void release() {
        if (locking_ == WriterLocking::for_life) {
            throw InvalidUse(UsageFault::lock_held_for_life);
        }
        if (has_open()) {
            throw InvalidUse(UsageFault::commit_still_open);
        }
        if (!acquired_) {
            throw InvalidUse(UsageFault::lock_not_held);
        }
        acquired_.reset();
    }

    Commit begin() {
        if (has_open()) {
            throw InvalidUse(UsageFault::commit_already_open);
        }
        if (holding() == WriterHolding::not_held) {
            throw InvalidUse(UsageFault::lock_not_held);
        }
        auto previous = [&] {
            if constexpr (requires { Space::template writer_snapshot<Check>(space_); }) {
                return Space::template writer_snapshot<Check>(space_);
            } else {
                return latest();
            }
        }();
        return start_snapshot(std::move(previous));
    }

    Commit begin_from(const Checkpoint &checkpoint) {
        if (has_open()) {
            throw InvalidUse(UsageFault::commit_already_open);
        }
        if (holding() == WriterHolding::not_held) {
            throw InvalidUse(UsageFault::lock_not_held);
        }
        auto previous = Snapshot<Space, Check>::from_checkpoint(space_, checkpoint);
        if (detail::wire(
                Space::publication(space_.context_handle()).load(std::memory_order_acquire)) !=
            detail::PointerAccess::word(previous.descriptor())) {
            throw InvalidUse(UsageFault::publication_moved);
        }
        return start_snapshot(std::move(previous));
    }
};
} // namespace gyldan::generations
