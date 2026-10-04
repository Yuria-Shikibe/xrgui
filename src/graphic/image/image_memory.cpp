module;
#include <mimalloc.h>
#include <cassert>

module mo_yanxi.graphic.image_memory;

namespace mo_yanxi::graphic {

image_memory::image_memory() : heap_(mi_heap_new()) {
    static_assert(MI_MALLOC_VERSION >= 3000, "image heaps require mimalloc 3 cross-thread heaps");
    if (!heap_) throw std::bad_alloc{};
}

image_memory::~image_memory() {
    assert(allocations_.load(std::memory_order_relaxed) == 0 && "image memory outlived its owner");
    mi_heap_destroy(heap_);
}

void* image_memory::do_allocate(std::size_t bytes, std::size_t alignment) {
    auto* result = mi_heap_malloc_aligned(heap_, bytes, alignment);
    if (!result) throw std::bad_alloc{};
#ifndef NDEBUG
    allocations_.fetch_add(1, std::memory_order_relaxed);
#endif
    return result;
}

void image_memory::do_deallocate(void* pointer, std::size_t, std::size_t) {
    mi_free(pointer);
#ifndef NDEBUG
    const auto previous = allocations_.fetch_sub(1, std::memory_order_relaxed);
    assert(previous != 0);
#endif
}

bool image_memory::do_is_equal(const std::pmr::memory_resource& other) const noexcept {
    return this == &other;
}

}
