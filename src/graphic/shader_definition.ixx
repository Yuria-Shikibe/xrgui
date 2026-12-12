module;
#include <vulkan/vulkan.h>
export module mo_yanxi.graphic.shader_definition;
import std;
export import mo_yanxi.graphic.shader_schema;
export import mo_yanxi.vk;
import mo_yanxi.platform.sha256;
import mo_yanxi.referenced_ptr;

export namespace mo_yanxi::graphic {
using shader_digest = std::array<std::uint8_t, 32>;
[[nodiscard]] shader_digest spirv_digest(vk::spirv_view code) {
	return platform::sha256(std::as_bytes(code.words()));
}

class shader_definition {
    struct owned_schema : referenced_object {
        const shader_schema value;
        explicit owned_schema(shader_schema schema) : value(std::move(schema)) {}
    };

    vk::shader_stage stage_;
    // Runtime snapshots use non-atomic reference counts. Keep their handles,
    // including copies and final release, on the same thread.
    referenced_ptr<owned_schema> owned_schema_;
    // Only generated schemas borrow static storage; owned views are derived on demand.
    shader_schema_view static_schema_{};
    shader_digest digest_{};
    std::string name_;
    shader_definition(vk::shader_stage stage, shader_schema schema, shader_digest digest, std::string name = {})
        : stage_(std::move(stage)), owned_schema_(std::in_place, std::move(schema)),
          digest_(std::move(digest)), name_(std::move(name)) {}
public:
    shader_definition() = default;
    // Runtime schemas are owned snapshots. Content identity is always derived from the actual code.
    [[nodiscard]] static std::vector<shader_definition> from_schemas(VkDevice device, vk::spirv_view code,
        std::span<const shader_entry_schema> entries, std::string name = {}) {
        if (entries.empty()) throw std::invalid_argument("shader schema has no entry points");
        const auto digest = spirv_digest(code);
        const vk::shader_module module{device, code};
        std::vector<shader_definition> result;
        result.reserve(entries.size());
        for (const auto& entry : entries)
            result.push_back(shader_definition{vk::shader_stage{module, entry.stage, entry.name}, entry.schema, digest, name});
        return result;
    }
    template<class Interface, class Entry>
        requires contains_type<Entry, typename Interface::entry_point_types>
    shader_definition(std::type_identity<Interface>, std::type_identity<Entry>,
        VkDevice device, vk::spirv_view code, vk::specialization_constants constants = {}, std::string name = {})
        : static_schema_(generated_shader_schema<Interface, Entry>()), digest_(spirv_digest(code)), name_(std::move(name)) {
        if (digest_ != Interface::spirv_sha256) throw std::invalid_argument(std::format("shader '{}' does not match its generated interface", name_));
        stage_ = vk::shader_stage{vk::shader_module{device, code}, vulkan_stage(Entry::stage), Entry::name, std::move(constants)};
    }
    [[nodiscard]] shader_definition with_specializations(vk::specialization_constants constants) const {
        auto result = *this;
        result.stage_ = stage_.with_specializations(std::move(constants));
        return result;
    }
    [[nodiscard]] const vk::shader_stage& stage() const & noexcept { return stage_; }
    [[nodiscard]] vk::shader_stage stage() && noexcept { return std::move(stage_); }
    [[nodiscard]] shader_schema_view schema() const & noexcept {
        return owned_schema_ ? owned_schema_->value.view() : static_schema_;
    }
    shader_schema_view schema() const && = delete;
    [[nodiscard]] shader_digest digest() const noexcept { return digest_; }
    [[nodiscard]] std::string_view name() const & noexcept { return name_; }
    std::string_view name() const && = delete;
};

template<class Interface, class Entry>
    requires contains_type<Entry, typename Interface::entry_point_types>
[[nodiscard]] shader_definition load_shader(VkDevice device, const std::filesystem::path& path,
    vk::specialization_constants constants = {}) {
    const auto binary = vk::read_spirv(path);
    return shader_definition{std::type_identity<Interface>{}, std::type_identity<Entry>{},
        device, binary, std::move(constants), path.stem().string()};
}
}
