module;

#include <mo_yanxi/enum_operator_gen.hpp>


export module mo_yanxi.gui.flags;

import std;

namespace mo_yanxi::gui{
export enum struct layout_invalidation : std::uint8_t{
	/**
	 * @brief Re-layout this element only without notifying ancestors.
	 */
	self,

	/**
	 * @brief This element is already up-to-date, but its required extent changed so ancestors must re-measure it.
	 */
	ancestors,

	/**
	 * @brief Mark this element dirty and propagate upward to the nearest relayout boundary or tree root.
	 */
	self_and_ancestors,

	/**
	 * @brief Mark this element and its entire subtree dirty, and propagate upward to the nearest relayout boundary or tree root.
	 */
	subtree_and_ancestors,
};

export enum struct layout_dirty_flags : std::uint8_t{
	none = 0,
	self = 1u << 0,
	subtree = 1u << 1,
	all = self | subtree,
};

BITMASK_OPS(export, layout_dirty_flags)
BITMASK_OPS_ADDITIONAL(export, layout_dirty_flags)

export struct layout_state{
private:
	layout_dirty_flags dirty_;
	bool relayout_boundary_;

public:
	constexpr void set_relayout_boundary(const bool enable) noexcept{
		relayout_boundary_ = enable;
	}

	[[nodiscard]] constexpr bool is_relayout_boundary() const noexcept{
		return relayout_boundary_;
	}

	constexpr bool mark_self_dirty() noexcept{
		const bool was_dirty = is_self_dirty();
		dirty_ |= layout_dirty_flags::self;
		return !was_dirty;
	}

	constexpr bool mark_subtree_dirty() noexcept{
		const bool was_dirty = is_subtree_dirty();
		dirty_ |= layout_dirty_flags::subtree;
		return !was_dirty;
	}

	[[nodiscard]] constexpr bool is_self_dirty() const noexcept{
		return (dirty_ & layout_dirty_flags::self) != layout_dirty_flags::none;
	}

	[[nodiscard]] constexpr bool is_subtree_dirty() const noexcept{
		return (dirty_ & layout_dirty_flags::subtree) != layout_dirty_flags::none;
	}

	[[nodiscard]] constexpr bool is_dirty() const noexcept{
		return dirty_ != layout_dirty_flags::none;
	}

	constexpr void clear() noexcept{
		dirty_ = layout_dirty_flags::none;
	}
};

static_assert(std::is_trivially_copyable_v<layout_state> && std::is_trivially_default_constructible_v<layout_state>);

export enum struct interactivity_flag : std::uint8_t{
	disabled = 0 ,

	self_interactable = 1 << 0,
	ppgt_interactable = 1 << 1,

	children_only = ppgt_interactable,
	enabled = ppgt_interactable | self_interactable,
	intercept = self_interactable,
};

BITMASK_OPS(export, interactivity_flag);
}
