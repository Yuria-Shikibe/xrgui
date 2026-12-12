module;
#include <vulkan/vulkan.h>

module mo_yanxi.graphic.render_graph;
import std;

namespace mo_yanxi::graphic::render_graph {
using graph_detail::resource_record;

//TODO make the non const as base version, and do const cast in const member function

resource_record& graph::resource(resource_key key) {
    return const_cast<resource_record&>(std::as_const(*this).resource(key));
}

const resource_record& graph::resource(resource_key key) const {
    const auto& result = allocation(key);
    if (key.version >= result.versions.size() || !result.versions[key.version].valid)
        throw graph_error{std::format("resource {} version {} is unknown or invalidated by pass removal", key.index, key.version)};
    return result;
}

resource_record& graph::allocation(resource_key key) {
    return const_cast<resource_record&>(std::as_const(*this).allocation(key));
}

const resource_record& graph::allocation(resource_key key) const {
    if (key.graph != identity_ || key.index >= resource_slots_.size())
        throw graph_error{"resource belongs to a different graph"};
    const auto& slot = resource_slots_[key.index];
    if (!slot.record || slot.generation != key.generation) throw graph_error{"resource has been removed"};
    return *slot.record;
}

resource_key graph::add_resource(resource_description description) {
    auto slot = std::ranges::find_if(resource_slots_, [](const auto& entry) {
        return !entry.record && entry.generation != std::numeric_limits<std::uint32_t>::max();
    });
    if (slot == resource_slots_.end()) {
        if (resource_slots_.size() == std::numeric_limits<std::uint32_t>::max())
            throw graph_error{"graph resource index capacity exceeded"};
        resource_slots_.push_back({});
        slot = std::prev(resource_slots_.end());
    }
    auto record = resources_.emplace(resource_record{std::move(description)});
    slot->record = std::addressof(*record);
    return {identity_, static_cast<std::uint32_t>(slot - resource_slots_.begin()), 0, slot->generation};
}

void graph::remove_resource(resource_key key) {
    const auto& entry = this->allocation(key);
    if (entry.export_) throw graph_error{"cannot remove an exported resource"};
    for (const auto& slot : passes_) if (slot.record)
        for (const auto& use : slot.record->uses)
            if (use.resource.index == key.index && use.resource.generation == key.generation)
                throw graph_error{"cannot remove a resource used by a pass"};
    auto& slot = resource_slots_[key.index];
    resources_.erase(resources_.get_iterator(slot.record));
    slot.record = nullptr;
    ++slot.generation;
}

void validate_image_description(const image_desc& d) {
    if (d.format == VK_FORMAT_UNDEFINED || d.extent.width == 0 || d.extent.height == 0 || d.extent.depth == 0 ||
        d.mip_levels == 0 || d.array_layers == 0 || d.aspects == 0 || !std::has_single_bit(std::uint32_t(d.samples)))
        throw graph_error{"invalid image allocation description"};
    if (d.mip_levels > std::bit_width(std::max({d.extent.width, d.extent.height, d.extent.depth})))
        throw graph_error{"image mip count exceeds its extent"};
    if ((d.type == VK_IMAGE_TYPE_1D && (d.extent.height != 1 || d.extent.depth != 1)) ||
        (d.type == VK_IMAGE_TYPE_2D && d.extent.depth != 1) ||
        (d.type == VK_IMAGE_TYPE_3D && d.array_layers != 1) ||
        (d.samples != VK_SAMPLE_COUNT_1_BIT && (d.mip_levels != 1 || d.type != VK_IMAGE_TYPE_2D)))
        throw graph_error{"image dimension, layers and sample count are inconsistent"};
}

image_ref graph::create_image(image_desc description, resource_lifetime lifetime) {
    if (lifetime == resource_lifetime::external)
        throw graph_error{"imported images require an explicit initial state"};
    validate_image_description(description);
    return image_ref{this->add_resource({description, lifetime, initial_content::undefined, {}})};
}

image_ref graph::import_image(image_desc description, image_state state, initial_content content) {
    if (content == initial_content::initialized && state.layout == VK_IMAGE_LAYOUT_UNDEFINED)
        throw graph_error{"initialized imported image requires its actual layout"};
    validate_image_description(description);
    return image_ref{this->add_resource({description, resource_lifetime::external, content, state})};
}

image_view graph::view(image_ref image) const {
    return this->view(image, std::get<image_desc>(this->resource(image.key()).description).full_range());
}

image_view graph::view(image_ref image, image_range range) const {
    const auto& desc = std::get<image_desc>(this->resource(image.key()).description);
    if (range.aspects == 0 || (range.aspects & desc.aspects) != range.aspects ||
        range.mip_count == 0 || range.first_mip >= desc.mip_levels || range.mip_count > desc.mip_levels - range.first_mip ||
        range.layer_count == 0 || range.first_layer >= desc.array_layers || range.layer_count > desc.array_layers - range.first_layer)
        throw graph_error{"image view lies outside its allocation"};
    return {image, range};
}

pass_builder graph::add_pass(std::string name, pass_kind kind) {
    auto slot = std::ranges::find_if(passes_, [](const auto& entry) {
        return !entry.record && entry.generation != std::numeric_limits<std::uint32_t>::max();
    });
    if (slot == passes_.end()) {
        if (passes_.size() == std::numeric_limits<std::uint32_t>::max())
            throw graph_error{"graph pass index capacity exceeded"};
        passes_.push_back({});
        slot = std::prev(passes_.end());
    }
    slot->record.emplace(pass_record{std::move(name), kind, {}, {}});
    return {*this, {identity_, static_cast<std::uint32_t>(slot - passes_.begin()), slot->generation}};
}

bool graph::contains(pass_ref ref) const noexcept {
    return ref.owner() == identity_ && ref.index() < passes_.size() &&
        passes_[ref.index()].generation == ref.generation() && passes_[ref.index()].record.has_value();
}
const pass_record& graph::pass(pass_ref ref) const {
    if (!contains(ref)) throw graph_error{"pass belongs to another graph or has been removed"};
    return *passes_[ref.index()].record;
}
pass_record& graph::pass(pass_ref ref) { return const_cast<pass_record&>(std::as_const(*this).pass(ref)); }

void graph::refresh_versions() {
    // Propagate through both resource version chains and the producer's other inputs.
    bool changed;
    do {
        changed = false;
        for (auto& resource : resources_) {
            for (std::size_t v = 1; v < resource.versions.size(); ++v) {
                auto& version = resource.versions[v];
                if (!version.valid) continue;
                bool valid = contains(version.producer) && resource.versions[version.predecessor].valid;
                if (valid) {
                    const auto& producer = pass(version.producer);
                    valid = std::ranges::all_of(producer.predecessors, [&](pass_ref ref) { return contains(ref); }) &&
                        std::ranges::all_of(producer.uses, [&](const resource_use& use) {
                            return allocation(use.resource).versions[use.resource.version].valid;
                        });
                }
                if (!valid) { version.valid = false; changed = true; }
            }
        }
    } while (changed);
    for (auto& resource : resources_) {
        resource.latest_version = 0;
        for (std::uint32_t v = 1; v < resource.versions.size(); ++v) {
            if (resource.versions[v].valid) resource.latest_version = v;
        }
    }
}

void graph::remove_pass(pass_ref ref) {
    (void)pass(ref);
    auto& slot = passes_[ref.index()];
    slot.record.reset();
    ++slot.generation;
    refresh_versions();
}
pass_builder graph::add_graphics(std::string name) { return this->add_pass(std::move(name), pass_kind::graphics); }
pass_builder graph::add_compute(std::string name) { return this->add_pass(std::move(name), pass_kind::compute); }
pass_builder graph::add_transfer(std::string name) { return this->add_pass(std::move(name), pass_kind::transfer); }
pass_builder graph::add_native_pass(std::string name) { return this->add_pass(std::move(name), pass_kind::native); }

void pass_builder::after(pass_ref predecessor) {
    graph_.validate(predecessor);
    if (predecessor == pass_) throw graph_error{"pass cannot depend on itself"};
    auto& entries = graph_.pass(pass_).predecessors;
    if (!std::ranges::contains(entries, predecessor)) entries.push_back(predecessor);
}

void graph::declare_use(pass_ref pass, resource_use use, VkImageUsageFlags image_usage, VkBufferUsageFlags buffer_usage) {
    auto& entry = this->resource(use.resource);
    auto& node = this->pass(pass);
    if (use.state.scope.stages == 0 || use.state.scope.access == 0)
        throw graph_error{std::format("pass '{}' requires an explicit access scope", node.name)};
    constexpr VkPipelineStageFlags2 transfer_stages = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT |
        VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_BLIT_BIT | VK_PIPELINE_STAGE_2_CLEAR_BIT | VK_PIPELINE_STAGE_2_RESOLVE_BIT;
    if (node.kind == pass_kind::compute &&
        (use.state.scope.stages & ~(VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT)) != 0)
        throw graph_error{"compute pass declares a non-compute access"};
    if (node.kind == pass_kind::transfer && (use.state.scope.stages & ~transfer_stages) != 0)
        throw graph_error{"transfer pass declares a non-transfer access"};
    if (node.kind == pass_kind::graphics &&
        (use.state.scope.stages & (VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | transfer_stages | VK_PIPELINE_STAGE_2_HOST_BIT)) != 0)
        throw graph_error{"graphics pass declares an access outside dynamic rendering"};
    if (const auto* range = std::get_if<image_range>(&use.range)) {
        (void)this->view(image_ref{use.resource}, *range);
        if (image_usage == 0 || use.state.layout == VK_IMAGE_LAYOUT_UNDEFINED)
            throw graph_error{"image access requires a usage and a defined layout"};
    } else {
        const auto& desc = std::get<buffer_desc>(entry.description);
        const auto bytes = std::get<buffer_range>(use.range);
        if (bytes.size == 0 || bytes.offset > desc.size || bytes.size > desc.size - bytes.offset || buffer_usage == 0)
            throw graph_error{"buffer access lies outside its allocation or has no usage"};
    }
    use.image_usage = image_usage;
    use.buffer_usage = buffer_usage;
    node.uses.push_back(std::move(use));
}

resource_key graph::declare_write(pass_ref pass, resource_use use, VkImageUsageFlags image_usage, VkBufferUsageFlags buffer_usage) {
    auto& entry = this->resource(use.resource);
    if (entry.export_) throw graph_error{"an exported resource cannot acquire another version"};
    if (use.resource.version != entry.latest_version)
        throw graph_error{std::format("write to stale version of resource {}; writes must extend its latest version", use.resource.index)};
    if (entry.versions.size() == std::numeric_limits<std::uint32_t>::max())
        throw graph_error{"resource version capacity exceeded"};
    entry.versions.reserve(entry.versions.size() + 1);
    this->declare_use(pass, use, image_usage, buffer_usage);
    auto& recorded = this->pass(pass).uses.back();
    const auto version = static_cast<std::uint32_t>(entry.versions.size());
    entry.versions.push_back({use.resource.version, pass, true});
    recorded.resource.version = entry.latest_version = version;
    return recorded.resource;
}

void graph::declare_image_export(image_ref image, image_state final_state, VkImageUsageFlags usage) {
    auto& entry = this->resource(image.key());
    if (image.key().version != entry.latest_version || final_state.layout == VK_IMAGE_LAYOUT_UNDEFINED)
        throw graph_error{"image export requires the final version and an explicit final layout"};
    entry.export_ = graph_detail::image_export{.state = final_state, .version = image.key().version, .usage = usage};
}

struct resource_cell {
    std::uint32_t resource;
    std::variant<image_range, buffer_range> range;
    std::vector<std::pair<std::uint32_t, const resource_use*>> uses;
};

bool intersects(const std::variant<image_range, buffer_range>& a, const std::variant<image_range, buffer_range>& b) noexcept {
    if (a.index() != b.index()) return false;
    if (const auto* image = std::get_if<image_range>(&a)) return render_graph::overlaps(*image, std::get<image_range>(b));
    return render_graph::overlaps(std::get<buffer_range>(a), std::get<buffer_range>(b));
}

bool has_write_access(VkAccessFlags2 access) noexcept {
    constexpr VkAccessFlags2 writes = VK_ACCESS_2_SHADER_WRITE_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT |
        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
        VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_HOST_WRITE_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    return (access & writes) != 0;
}

access_state merge_scope(access_state a, access_state b) noexcept {
    return {a.stages | b.stages, a.access | b.access};
}

compiled_graph graph::compile() const {
    compiled_graph result;
    result.identity_ = identity_;
    result.sampler_count_ = sampler_count_;
    for (std::uint32_t i = 0; i < resource_slots_.size(); ++i) {
        const auto& slot = resource_slots_[i];
        if (!slot.record) continue;
        const auto& entry = *slot.record;
        if (entry.export_ && !entry.versions[*entry.export_->version].valid)
            throw graph_error{std::format("export of resource {} version {} was invalidated by pass removal", i, *entry.export_->version)};
        result.resource_keys_.push_back({identity_, i, 0, slot.generation});
        result.resource_indices_.emplace(i, static_cast<std::uint32_t>(result.resources_.size()));
        result.descriptions_.push_back(entry);
        result.resources_.push_back(entry);
        result.resources_.back().image_usage = entry.export_ ? entry.export_->usage : 0;
        result.resources_.back().buffer_usage = 0;
    }
    for (std::uint32_t i = 0; i < passes_.size(); ++i) {
        const auto& slot = passes_[i];
        if (!slot.record) continue;
        result.pass_keys_.push_back(pass_ref{identity_, i, slot.generation});
        result.pass_indices_.emplace(i, static_cast<std::uint32_t>(result.passes_.size()));
        result.passes_.push_back(*slot.record);
    }
    // Keep public handles in the snapshot; only the compiler's local copy uses dense indices.
    auto passes = result.passes_;
    for (auto& node : passes) {
        for (const auto predecessor : node.predecessors) {
            if (!contains(predecessor))
                throw graph_error{std::format("pass '{}' depends on removed pass slot {} generation {}", node.name, predecessor.index(), predecessor.generation())};
        }
        for (auto& use : node.uses) {
            try { (void)resource(use.resource); }
            catch (const graph_error& error) { throw graph_error{std::format("pass '{}': {}", node.name, error.what())}; }
            use.resource.index = result.resolve(use.resource);
            auto& entry = result.resources_[use.resource.index];
            entry.image_usage |= use.image_usage;
            entry.buffer_usage |= use.buffer_usage;
        }
    }
    const auto& resources = result.resources_;
    result.barriers_.resize(passes.size());
    result.lifetimes_.resize(resources.size());

    std::vector<std::vector<std::uint32_t>> successors(passes.size());
    std::vector<std::uint32_t> indegrees(passes.size());
    auto edge = [&](std::uint32_t from, std::uint32_t to) {
        if (from == to || std::ranges::contains(successors[from], to)) return;
        successors[from].push_back(to);
        ++indegrees[to];
    };
    for (std::uint32_t p = 0; p < passes.size(); ++p) {
        for (const auto predecessor : passes[p].predecessors) edge(result.resolve(predecessor), p);
        const auto& uses = passes[p].uses;
        for (std::size_t i = 0; i < uses.size(); ++i) for (std::size_t j = i + 1; j < uses.size(); ++j) {
            if (uses[i].resource.index != uses[j].resource.index || !render_graph::intersects(uses[i].range, uses[j].range)) continue;
            if (render_graph::writes(uses[i].access) || render_graph::writes(uses[j].access) || uses[i].state.layout != uses[j].state.layout)
                throw graph_error{std::format("pass '{}' has overlapping incompatible accesses to resource {}; use one read_write declaration or separate passes",
                    passes[p].name, uses[i].resource.index)};
        }
    }

    // Partition resources at access boundaries so disjoint mip/layer/byte ranges remain independent.
    std::vector<resource_cell> cells;
    for (std::uint32_t r = 0; r < resources.size(); ++r) {
        const auto first_cell = cells.size();
        if (const auto* image = std::get_if<image_desc>(&resources[r].description)) {
            auto aspects = image->aspects;
            while (aspects != 0) {
                const auto bit = VkImageAspectFlags{1} << std::countr_zero(aspects);
                aspects &= ~bit;
                for (std::uint32_t mip = 0; mip < image->mip_levels; ++mip)
                    for (std::uint32_t layer = 0; layer < image->array_layers; ++layer)
                        cells.push_back({r, image_range{bit, mip, 1, layer, 1}, {}});
            }
        } else {
            std::vector<VkDeviceSize> boundaries{0, std::get<buffer_desc>(resources[r].description).size};
            for (const auto& pass : passes) for (const auto& use : pass.uses) if (use.resource.index == r) {
                const auto range = std::get<buffer_range>(use.range);
                boundaries.push_back(range.offset);
                boundaries.push_back(range.offset + range.size);
            }
            std::ranges::sort(boundaries);
            boundaries.erase(std::unique(boundaries.begin(), boundaries.end()), boundaries.end());
            for (std::size_t i = 1; i < boundaries.size(); ++i)
                cells.push_back({r, buffer_range{boundaries[i - 1], boundaries[i] - boundaries[i - 1]}, {}});
        }
        for (std::size_t c = first_cell; c < cells.size(); ++c)
            for (std::uint32_t p = 0; p < passes.size(); ++p)
                for (const auto& use : passes[p].uses)
                    if (use.resource.index == r && render_graph::intersects(cells[c].range, use.range))
                        cells[c].uses.emplace_back(p, &use);
    }

    for (const auto& cell : cells) {
        const auto& resource = resources[cell.resource];
        bool initialized = resource.content == initial_content::initialized;
        optional_graph_index writer{};
        std::vector<std::uint32_t> readers;
        auto require_content = [&](std::uint32_t pass) {
            if (!initialized) throw graph_error{std::format("pass '{}' reads uninitialized contents of resource {}",
                passes[pass].name, cell.resource)};
        };
        for (std::uint32_t version = 0; version <= resource.latest_version; ++version) {
            if (!resource.versions[version].valid) continue;
            for (const auto& [pass, use] : cell.uses) {
                if (use->resource.version != version || !render_graph::writes(use->access)) continue;
                if (render_graph::reads(use->access)) require_content(pass);
                if (writer) edge(*writer, pass);
                for (const auto reader : readers) edge(reader, pass);
                readers.clear();
                writer = pass;
                initialized = true;
            }
            for (const auto& [pass, use] : cell.uses) {
                if (use->resource.version != version || render_graph::writes(use->access)) continue;
                require_content(pass);
                if (writer) edge(*writer, pass);
                readers.push_back(pass);
            }
            if (version == resource.latest_version) break;
        }
        if (resource.export_ && !initialized)
            throw graph_error{std::format("exported resource {} contains an uninitialized subresource", cell.resource)};
    }

    std::priority_queue<std::uint32_t, std::vector<std::uint32_t>, std::greater<>> ready;
    for (std::uint32_t p = 0; p < passes.size(); ++p) if (indegrees[p] == 0) ready.push(p);
    while (!ready.empty()) {
        const auto pass = ready.top();
        ready.pop();
        result.order_.push_back(pass);
        for (const auto next : successors[pass]) if (--indegrees[next] == 0) ready.push(next);
    }
    if (result.order_.size() != passes.size()) {
        std::string names;
        for (std::size_t p = 0; p < passes.size(); ++p) if (indegrees[p] != 0) {
            if (!names.empty()) names += ", ";
            names += passes[p].name;
        }
        throw graph_error{std::format("render graph contains a dependency cycle involving {}", names)};
    }

    std::vector<std::uint32_t> positions(passes.size());
    for (std::uint32_t position = 0; position < result.order_.size(); ++position) {
        const auto p = result.order_[position];
        positions[p] = position;
        for (const auto& use : passes[p].uses) {
            auto& lifetime = result.lifetimes_[use.resource.index];
            lifetime.include(position);
        }
    }

    for (auto& cell : cells) {
        const auto& resource = resources[cell.resource];
        std::ranges::stable_sort(cell.uses, {}, [&](const auto& use) { return positions[use.first]; });
        auto layout = resource.initial_state.layout;
        access_state writer = render_graph::has_write_access(resource.initial_state.scope.access) ? resource.initial_state.scope : access_state{};
        access_state readers = writer.access == 0 ? resource.initial_state.scope : access_state{};
        access_state visible{};
        auto barrier = [&](barrier_batch& batch, image_state destination) {
            const image_state source{render_graph::merge_scope(writer, readers), layout};
            if (const auto* range = std::get_if<image_range>(&cell.range))
                batch.images.push_back({cell.resource, *range, source, destination});
            else batch.buffers.push_back({cell.resource, std::get<buffer_range>(cell.range), source.scope, destination.scope});
        };
        for (std::size_t i = 0; i < cell.uses.size();) {
            const auto pass = cell.uses[i].first;
            const auto* use = cell.uses[i].second;
            auto state = use->state;
            ++i;
            while (i < cell.uses.size() && cell.uses[i].first == pass) {
                state.scope = render_graph::merge_scope(state.scope, cell.uses[i].second->state.scope);
                ++i;
            }
            const bool is_write = render_graph::writes(use->access);
            const bool layout_change = std::holds_alternative<image_range>(cell.range) && layout != state.layout;
            const bool new_visibility = writer.access != 0 &&
                ((state.scope.stages & visible.stages) != state.scope.stages ||
                 (state.scope.access & visible.access) != state.scope.access);
            if (layout_change) {
                // Make the previous layout's writes visible to every reader of the new layout.
                auto destination = state;
                if (!is_write) {
                    for (auto next = i; next < cell.uses.size(); ++next) {
                        const auto& future = *cell.uses[next].second;
                        if (render_graph::writes(future.access) || future.state.layout != state.layout) break;
                        destination.scope = render_graph::merge_scope(destination.scope, future.state.scope);
                    }
                }
                barrier(result.barriers_[pass], destination);
                writer = {};
                readers = {};
                visible = {};
            } else if ((is_write && (writer.stages | readers.stages) != 0) || (!is_write && new_visibility)) {
                barrier(result.barriers_[pass], state);
            }
            if (is_write) {
                writer = state.scope;
                readers = {};
                visible = {};
            } else {
                readers = render_graph::merge_scope(readers, state.scope);
                visible = render_graph::merge_scope(visible, state.scope);
            }
            layout = state.layout;
        }
        if (resource.export_) barrier(result.epilogue_, resource.export_->state);
    }
    return result;
}


std::uint32_t compiled_graph::resolve(resource_key key) const {
    const auto found = resource_indices_.find(key.index);
    if (key.graph != identity_ || found == resource_indices_.end())
        throw graph_error{"resource does not belong to this compiled graph"};
    const auto index = found->second;
    if (resource_keys_[index].generation != key.generation || key.version >= resources_[index].versions.size() ||
        !resources_[index].versions[key.version].valid)
        throw graph_error{"resource generation or version does not belong to this compiled graph"};
    return index;
}

std::uint32_t compiled_graph::resolve(pass_ref pass) const {
    const auto found = pass_indices_.find(pass.index());
    if (pass.owner() != identity_ || found == pass_indices_.end() || pass_keys_[found->second] != pass)
        throw graph_error{"pass does not belong to this compiled graph"};
    return found->second;
}

bool compiled_graph::same_structure(const compiled_graph& other) const noexcept {
    if (sampler_count_ != other.sampler_count_) return false;
    if (resources_.size() != other.resources_.size() || passes_.size() != other.passes_.size()) return false;
    for (std::size_t i = 0; i < resources_.size(); ++i) {
        const auto& a = resources_[i];
        const auto& b = other.resources_[i];
        if (a.description.index() != b.description.index() || a.lifetime != b.lifetime || a.content != b.content ||
            a.initial_state != b.initial_state || a.image_usage != b.image_usage ||
            a.buffer_usage != b.buffer_usage || a.latest_version != b.latest_version ||
            a.export_.has_value() != b.export_.has_value()) return false;
        if (a.export_) {
            const auto& export_a = *a.export_;
            const auto& export_b = *b.export_;
            if (export_a.state != export_b.state || export_a.usage != export_b.usage ||
                export_a.version.has_value() != export_b.version.has_value() ||
                (export_a.version && *export_a.version != *export_b.version)) return false;
        }
        if (const auto* x = std::get_if<image_desc>(&a.description)) {
            const auto& y = std::get<image_desc>(b.description);
            if (x->format != y.format || x->extent.width != y.extent.width || x->extent.height != y.extent.height ||
                x->extent.depth != y.extent.depth || x->mip_levels != y.mip_levels || x->array_layers != y.array_layers ||
                x->samples != y.samples || x->type != y.type || x->aspects != y.aspects || x->flags != y.flags) return false;
        } else {
            const auto& buffer_a = std::get<buffer_desc>(a.description);
            const auto& buffer_b = std::get<buffer_desc>(b.description);
            if (buffer_a.size != buffer_b.size || buffer_a.element_stride != buffer_b.element_stride) return false;
        }
    }
    for (std::size_t i = 0; i < passes_.size(); ++i) {
        const auto& a = passes_[i];
        const auto& b = other.passes_[i];
        if (a.kind != b.kind || a.predecessors.size() != b.predecessors.size() || a.uses.size() != b.uses.size()) return false;
        for (std::size_t j = 0; j < a.predecessors.size(); ++j)
            if (resolve(a.predecessors[j]) != other.resolve(b.predecessors[j])) return false;
        for (std::size_t j = 0; j < a.uses.size(); ++j) {
            const auto& x = a.uses[j];
            const auto& y = b.uses[j];
            if (resolve(x.resource) != other.resolve(y.resource) || x.resource.version != y.resource.version ||
                x.range != y.range || x.access != y.access || x.state != y.state) return false;
        }
    }
    return true;
}

}
