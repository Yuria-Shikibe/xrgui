module;
#include <cassert>
#ifndef XRGUI_FUCK_MSVC_INCLUDE_CPP_HEADER_IN_MODULE
#include <gtl/phmap.hpp>
#endif

export module mo_yanxi.graphic.image_atlas.storage;
import std;
import mo_yanxi.ext.array_queue;
import mo_yanxi.graphic.image_memory;
#ifdef XRGUI_FUCK_MSVC_INCLUDE_CPP_HEADER_IN_MODULE
import <gtl/phmap.hpp>;
#endif

namespace mo_yanxi::graphic {

// Capacity is covered by the loader's outstanding-ticket limit.
export template <class T, std::size_t Capacity> class atlas_queue {
    std::mutex mutex_;
    array_queue<T, Capacity> items_;

  public:
    void push(T item) noexcept {
        std::lock_guard lock(mutex_);
        assert(!items_.full());
        items_.push_back(item);
    }
    bool try_dequeue(T &item) noexcept {
        std::lock_guard lock(mutex_);
        if (items_.empty())
            return false;
        item = items_.front();
        items_.pop_front();
        return true;
    }
};

struct atlas_name_hash {
    using is_transparent = void;
    std::size_t operator()(std::string_view value) const noexcept {
        return std::hash<std::string_view>{}(value);
    }
};

export template <class T>
using atlas_names = gtl::parallel_flat_hash_map_m<
    std::pmr::string, T, atlas_name_hash, std::equal_to<>,
    image_allocator<std::pair<const std::pmr::string, T>>, 4>;

// Independent instances preserve the CPU/GPU/budget/completion wake domains.
export class atlas_event {
    std::atomic_uint64_t epoch_{};

  public:
    std::uint64_t observe() const noexcept { return epoch_.load(std::memory_order_acquire); }
    void wait(std::uint64_t observed) const noexcept { epoch_.wait(observed, std::memory_order_acquire); }
    void notify() noexcept {
        epoch_.fetch_add(1, std::memory_order_release);
        epoch_.notify_all();
    }
};

} // namespace mo_yanxi::graphic
