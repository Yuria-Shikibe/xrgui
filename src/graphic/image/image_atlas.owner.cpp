module;
#include <vulkan/vulkan.h>
#include <cassert>

module mo_yanxi.graphic.image_atlas;

namespace mo_yanxi::graphic {
struct image_atlas::state {
    using page_slot = atlas_slot<image_page>;
    image_memory memory;
    async_image_loader loader;
    image_page_sampler_indices samplers;
    atlas_names<referenced_ptr<page_slot>> pages;

    explicit state(image_atlas_config config)
        : loader(&memory, config.ctx_info, config.graphic_family_index, *config.submission_queue,
                 *config.image_view_registry),
          samplers(std::move(config.page_sampler_indices)), pages(decltype(pages)::allocator_type{&memory}) {}

    ~state() {
        loader.request_stop();
        loader.registry().retire_atlas(&memory);
        pages.for_each([](const decltype(pages)::value_type &pair) {
            if (pair.second->value)pair.second->value->release_names();
        });
        pages.for_each([](const decltype(pages)::value_type &pair) {
            assert(pair.second.use_count() == 1);
            if (pair.second->value)pair.second->value->assert_released();
        });
        pages.clear();
    }

    state(const state& other) = delete;
    state(state&& other) noexcept = delete;
    state& operator=(const state& other) = delete;
    state& operator=(state&& other) noexcept = delete;
};

image_atlas::image_atlas() = default;

image_atlas::image_atlas(image_atlas_config config) {
    if (!config.image_view_registry || !config.submission_queue)
        throw std::invalid_argument("atlas requires registry and queue");

    if (config.ctx_info.device != config.submission_queue->device)
        throw std::invalid_argument("atlas queue belongs to a different device");

    for (const auto sampler : config.page_sampler_indices | std::views::values)
        if (sampler != auto_sampler_index && !config.image_view_registry->contains_sampler(sampler))
            throw std::invalid_argument("unregistered atlas sampler");

    state_ = std::make_unique<state>(std::move(config));
}

image_page &image_atlas::create_image_page(std::string_view name, const image_page_config &config) {
    if (!state_)
        throw std::logic_error("uninitialized image atlas");
    if (state_->loader.stop_requested())
        throw image_loader_stopped{};
    using slot_type = state::page_slot;
    referenced_ptr<slot_type> slot;
    bool inserted = false;
    const auto hash = state_->pages.hash(name);
    state_->pages.with_submap_m(state_->pages.subidx(hash), [&](auto &map) {
        if (auto found = map.find(name, hash); found != map.end())
            slot = found->second;
        else {
            // Construct throwing arguments before GTL reserves an entry.
            slot = make_image_object<slot_type>(&state_->memory);
            map.emplace(std::pmr::string(name, &state_->memory), slot);
            inserted = true;
        }
    });
    if (inserted) {
        try {
            auto it = state_->samplers.find(config.usage);
            slot->value.emplace(state_->loader,
                                it == state_->samplers.end() ? auto_sampler_index : it->second, config);
        } catch (...) {
            slot->error = std::current_exception();
            slot->publish();
            state_->loader.submissions().notify();
            state_->pages.erase_if(name, [&](const auto &pair) { return pair.second == slot; });
            std::rethrow_exception(slot->error);
        }
        slot->publish();
        state_->loader.submissions().notify();
    }
    auto &page = slot->get(state_->loader.submissions());
    if (!page.matches(config))
        throw std::invalid_argument("image page already exists with different configuration");
    return page;
}

image_page *image_atlas::find_page(std::string_view name) const {
    if (!state_)
        return nullptr;
    referenced_ptr<state::page_slot> slot;
    state_->pages.if_contains(name, [&](const auto &pair) { slot = pair.second; });
    return slot ? std::addressof(slot->get(state_->loader.submissions())) : nullptr;
}

image_page &image_atlas::operator[](std::string_view name) const {
    auto *page = find_page(name);
    if (!page)
        throw std::out_of_range("image page not found");
    return *page;
}

borrowed_image_region image_atlas::find(std::string_view name) const {
    const auto dot = name.find('.');
    if (dot == std::string_view::npos)
        return {};
    if (auto *page = find_page(name.substr(0, dot)))
        return page->find(name.substr(dot + 1));
    return {};
}

borrowed_image_region image_atlas::at(std::string_view name) const {
    auto result = find(name);
    if (!result)
        throw std::out_of_range("image region not found");
    return result;
}

void image_atlas::request_stop() noexcept {
    if (state_)
        state_->loader.request_stop();
}
void image_atlas::wait_load() const {
    if (state_)
        state_->loader.wait();
}
bool image_atlas::is_loading() const noexcept {
    return state_ && state_->loader.is_loading();
}

image_loader_statistics image_atlas::statistics() const {
    return state_ ? state_->loader.statistics() : image_loader_statistics{};
}

void image_atlas::clean_unused() {
    if (!state_)
        return;
    std::pmr::vector<image_page *> pages{&state_->memory};
    state_->pages.for_each([&](const auto &pair) {
        if (pair.second->completed.load(std::memory_order_acquire) && pair.second->value)
            pages.push_back(std::addressof(*pair.second->value));
    });
    for (auto *page : pages)
        page->clear_unused();
}

image_atlas::image_atlas(image_atlas &&) noexcept = default;

image_atlas &image_atlas::operator=(image_atlas &&other) noexcept = default;

image_atlas::~image_atlas() = default;
} // namespace mo_yanxi::graphic
