module;

#include <cassert>

export module mo_yanxi.gui.elem.table;

export import mo_yanxi.gui.layout.policies;
export import mo_yanxi.gui.layout.cell;
export import mo_yanxi.gui.elem.celled_group;
import mo_yanxi.gui.util;
import std;

namespace mo_yanxi::gui{
export struct table : universal_group<layout::box_cell>{
private:
	math::vec2 gap_{};
	math::vec2 compute(math::vec2 available, bool arrange);

	align::pos entire_align_{align::pos::center};
	layout::directional_layout_specifier direction_{layout::directional_layout_specifier::fixed(layout::direction::horizontal)};
	layout::sizing sizing_{layout::sizing::intrinsic};

public:
	[[nodiscard]] table(scene& scene, elem* parent)
		: universal_group(scene, parent){
	}

	void set_entire_align(const align::pos align){
		if(util::try_modify(entire_align_, align)){
			notify_isolated_layout_changed();
		}
	}

	[[nodiscard]] align::pos get_entire_align() const{
		return entire_align_;
	}

	[[nodiscard]] layout::direction get_direction() const noexcept override{
		return direction_.self();
	}

	[[nodiscard]] layout::directional_layout_specifier get_layout_specifier() const noexcept{
		return direction_;
	}

	void set_sizing(layout::sizing policy){
		if(policy != sizing_){
			sizing_ = policy;
			notify_layout_changed(propagate_mask::upper | propagate_mask::force_upper);
		}
	}

	void set_gap(math::vec2 value){
		if(util::try_modify(gap_,value)) notify_layout_changed(propagate_mask::upper | propagate_mask::force_upper);
	}
	void layout_elem() override{
		auto bounds = clip_border_from(restriction_extent,border_extent());
		if(sizing_ != layout::sizing::assigned && !bounds.tight())
			resize(pre_acquire_size_impl(bounds).value()+border_extent(),propagate_mask::force_upper);
		compute(content_extent(),true);
		universal_group::layout_elem();
	}
	table& end_line(){
		if(!cells_.empty() && !cells_.back().cell.end_line){
			cells_.back().cell.end_line = true;
			notify_layout_changed(propagate_mask::upper | propagate_mask::force_upper);
		}
		return *this;
	}
	void set_edge_pad(align::spacing value){ set_self_border(value); }
	void set_edge_pad(float value){ set_edge_pad({value,value,value,value}); }

protected:
	bool set_direction_impl(const layout::direction_setting setting) override{
		return util::update_direction_setting(
			setting,
			direction_,
			[this]{
				return util::direction_or_none(search_parent_direction(true));
			},
			[](const layout::direction parent_policy, const layout::layout_specifier specifier){
				return layout::directional_layout_specifier{specifier}.cache_from(parent_policy);
			},
			[this](const layout::direction policy){
				return direction_.cache_from(policy);
			},
			[this](const auto&){
				notify_layout_changed(propagate_mask::upper | propagate_mask::force_upper);
			}
		);
	}

	std::optional<math::vec2> pre_acquire_size_impl(layout::constraints limits) override{
		auto size = compute(limits.potential_extent(),false);
		if(sizing_ == layout::sizing::prefer) size.max(get_prefer_content_extent().value_or(math::vec2{}));
		return limits.clamp(size);
	}
};

export struct form : table {
	form(scene& s, elem* parent) : table(s,parent){
		set_layout_spec(layout::direction::horizontal);
		set_entire_align(align::pos::top_left);
	}
	template <invocable_elem_init_func Label, invocable_elem_init_func Field>
	auto add_row(Label&& label, Field&& field){
		create_back(std::forward<Label>(label)).cell().fit_content();
		auto result = create_back(std::forward<Field>(field));
		result.cell().width(layout::fill()).height(layout::content()).set_end_line();
		return result;
	}
};
}
