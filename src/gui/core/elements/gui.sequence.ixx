export module mo_yanxi.gui.elem.sequence;

export import mo_yanxi.gui.elem.celled_group;
import std;

namespace mo_yanxi::gui{


export
struct sequence : celled_group<cell_adaptor<layout::linear_cell>>{
private:
	layout::directional_layout_specifier policy_{util::cache_layout_specifier_from_parent(
		layout::directional_layout_specifier::identity(),
		search_parent_direction(true)
	)};
	layout::justify justify_{};
	std::optional<layout::justify> last_justify_;
	layout::item_align alignment_{};
	float gap_{}, line_gap_{};
	bool wrap_{}, reverse_{};
	template <typename T>
	void change(T& field, T value){
		if(util::try_modify(field, value)) notify_layout_changed(propagate_mask::upper | propagate_mask::force_upper);
	}
	layout::sizing sizing_{};

public:
	[[nodiscard]] inline sequence(scene& scene, elem* parent, const layout::directional_layout_specifier policy)
		: universal_group(scene, parent),
		  policy_(policy){
	}

	[[nodiscard]] inline sequence(scene& scene, elem* parent)
		: sequence(scene, parent, layout::directional_layout_specifier::fixed(layout::direction::vertical)){
	}

	void set_wrap(bool value){ change(wrap_, value); }
	void set_wrap_reverse(bool value){ change(reverse_, value); }
	void set_line_gap(float value){ change(line_gap_, std::max(value,0.f)); }
	void set_gap(float value){ change(gap_, std::max(value,0.f)); }
	void set_justify(layout::justify value){ change(justify_, value); }
	void set_last_justify(std::optional<layout::justify> value){ change(last_justify_,value); }
	void set_align_items(layout::item_align value){ change(alignment_,value); }
protected:
	struct entry {
		adaptor_type* slot;
		layout::allocation_item main;
		float before{}, after{}, cross{};
	};
	virtual void select_entries(std::span<entry>& entries, math::vec2 available, float gap, bool arrange){}
	entry measure_item(adaptor_type& slot, math::vec2 available) const;
	math::vec2 flow(layout::constraints limits, bool arrange);
	std::optional<math::vec2> pre_acquire_size_impl(layout::constraints extent) override;

public:
	[[nodiscard]] inline layout::directional_layout_specifier get_layout_specifier() const noexcept{
		return policy_;
	}

	void set_sizing(layout::sizing value){ change(sizing_,value); }

	[[nodiscard]] inline layout::direction get_direction() const noexcept override{
		return policy_.self();
	}

	[[nodiscard]] inline layout::sizing get_sizing() const noexcept{
		return sizing_;
	}

	void layout_elem() override;

protected:
	inline bool set_direction_impl(const layout::direction_setting setting) override{
		return util::update_direction_setting(
			setting,
			policy_,
			[this]{ return util::direction_or_none(search_parent_direction(true)); },
			[](const layout::direction parent_policy, const layout::layout_specifier specifier){
				return layout::directional_layout_specifier{specifier}.cache_from(parent_policy);
			},
			[this](const layout::direction policy){
				return policy_.cache_from(policy);
			},
			[this](const auto&){
				notify_layout_changed(propagate_mask::upper | propagate_mask::force_upper);
			}
		);
	}
};

export struct row : sequence {
	row(scene& s, elem* parent) : sequence(s,parent,layout::direction::horizontal) {}
};
export struct column : sequence {
	column(scene& s, elem* parent) : sequence(s,parent,layout::direction::vertical) {}
};
}
