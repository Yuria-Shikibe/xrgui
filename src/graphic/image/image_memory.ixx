module;

#include <cassert>
#include "image_memory.fwd.h"

export module mo_yanxi.graphic.image_memory;
import std;
export import mo_yanxi.referenced_ptr;


namespace mo_yanxi::graphic {

// Containers borrow this domain. Its owner must destroy every payload first.
export class image_memory final : public std::pmr::memory_resource {
    mi_heap_s* heap_;
#ifndef NDEBUG
    std::atomic_size_t allocations_{};
#endif

    void* do_allocate(std::size_t bytes, std::size_t alignment) override;
    void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override;
    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override;

public:
    image_memory();
    image_memory(const image_memory&) = delete;
    image_memory& operator=(const image_memory&) = delete;
    ~image_memory() override;
};

// allocator2d already passes its allocator explicitly to nested objects; unlike
// polymorphic_allocator this adapter must not inject a second allocator argument.
export template <class T> struct image_allocator {
    using value_type = T;
    std::pmr::memory_resource *memory{std::pmr::get_default_resource()};

    image_allocator() = default;
    explicit image_allocator(std::pmr::memory_resource *resource) noexcept : memory(resource) {}
    template <class U> image_allocator(const image_allocator<U> &other) noexcept : memory(other.memory) {}
    T *allocate(std::size_t count) {
        if (count > std::numeric_limits<std::size_t>::max() / sizeof(T))
            throw std::bad_array_new_length{};
        return static_cast<T *>(memory->allocate(count * sizeof(T), alignof(T)));
    }
    void deallocate(T *pointer, std::size_t count) noexcept {
        memory->deallocate(pointer, count * sizeof(T), alignof(T));
    }
    template <class U> bool operator==(const image_allocator<U> &other) const noexcept {
        return memory == other.memory;
    }
};

export template <class T> struct image_heap_object : referenced_value_atomic {
    std::pmr::memory_resource *memory;

    explicit image_heap_object(std::pmr::memory_resource *resource) noexcept : memory(resource) {}
    image_heap_object(const image_heap_object&) = delete;
    image_heap_object& operator=(const image_heap_object&) = delete;
    void ref_retire() const noexcept {
        auto *object = const_cast<T *>(static_cast<const T *>(this));
        auto *resource = memory;
        std::destroy_at(object);
        resource->deallocate(object, sizeof(T), alignof(T));
    }
};

export template <class T, class... Args>
referenced_ptr<T> make_image_object(std::pmr::memory_resource *memory, Args &&...args) {
    auto *storage = static_cast<T *>(memory->allocate(sizeof(T), alignof(T)));
    try {
        return referenced_ptr<T>{std::construct_at(storage, memory, std::forward<Args>(args)...)};
    } catch (...) {
        memory->deallocate(storage, sizeof(T), alignof(T));
        throw;
    }
}

} // namespace mo_yanxi::graphic
