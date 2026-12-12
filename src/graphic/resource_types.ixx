module;


export module mo_yanxi.graphic.resource_types;
import std;

export namespace mo_yanxi::graphic {

// Physical allocation category, distinct from a shader's binding role.
enum class resource_type : std::uint8_t{
	unknown, image, buffer
};

enum class resource_kind : std::uint8_t{
	sampled_image,
	storage_image,

	combined_image_sampler,
	sampler,

	uniform_buffer,
	storage_buffer,
	push_constant
};

enum class resource_access : std::uint8_t {
    none = 0,
    read = 1,
    write = 2,
    read_write = read | write
};

enum class image_dimension : std::uint8_t{
	none, d1, d2, d3, cube
};

//TODO use bit mask gen header here

[[nodiscard]] constexpr resource_access operator|(resource_access lhs, resource_access rhs) noexcept {
    return static_cast<resource_access>(std::to_underlying(lhs) | std::to_underlying(rhs));
}

[[nodiscard]] constexpr resource_access operator&(resource_access lhs, resource_access rhs) noexcept {
    return static_cast<resource_access>(std::to_underlying(lhs) & std::to_underlying(rhs));
}

constexpr resource_access& operator|=(resource_access& lhs, resource_access rhs) noexcept {
    return lhs = lhs | rhs;
}

constexpr resource_access& operator&=(resource_access& lhs, resource_access rhs) noexcept {
    return lhs = lhs & rhs;
}

}
