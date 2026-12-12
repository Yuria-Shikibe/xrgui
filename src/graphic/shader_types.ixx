export module mo_yanxi.graphic.shader_types;
import std;
export import mo_yanxi.graphic.resource_types;

export namespace mo_yanxi::graphic {

enum class shader_stage { vertex, fragment, compute };
enum class scalar_kind { boolean, i8, u8, i16, u16, i32, u32, i64, u64, f16, f32, f64, address };

struct half_bits {
    std::uint16_t bits;
};

struct device_address {
    std::uint64_t bits;
};

static_assert(sizeof(half_bits) == 2 && sizeof(device_address) == 8);

// Reflected shader binding metadata; not a descriptor address (set, binding).
struct shader_binding_info {
    resource_kind kind;
    resource_access access;
	image_dimension dimension;

	bool arrayed;
	bool multisampled;

    std::uint32_t set;
    std::uint32_t binding;
    std::size_t count;

    constexpr bool operator==(const shader_binding_info&) const = default;
};

}
