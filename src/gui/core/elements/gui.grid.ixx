module;

#include <cassert>

#ifndef XRGUI_FUCK_MSVC_INCLUDE_CPP_HEADER_IN_MODULE
#include <gch/small_vector.hpp>
#endif

export module mo_yanxi.gui.elem.grid;

import mo_yanxi.gui.elem.celled_group;
import mo_yanxi.math;
import std;


#ifdef XRGUI_FUCK_MSVC_INCLUDE_CPP_HEADER_IN_MODULE
import <gch/small_vector.hpp>;
#endif

namespace mo_yanxi::gui{

export enum struct grid_extent_type : std::uint8_t{
	src_extent,
	src_dst,
	margin,
	dst_extent, //Reversed src_extent
};

enum struct fallback_strategy : std::uint8_t{
	shrink_or_hide,
	hide,
};



export
struct grid_capture_size{
	fallback_strategy fall{};
	grid_extent_type type{};
	std::uint16_t desc[2]{};
};

export
struct grid_cell : layout::basic_cell{
	math::vector2<grid_capture_size> extent{};

	grid_cell& set_extent(const math::vector2<grid_capture_size> extent) noexcept {
		this->extent = extent;
		return *this;
	}
};

export struct repeat_track {
	std::uint32_t count{};
	layout::track spec{};
};
export struct grid_tracks {
	mr::vector<layout::track> heads;
};
export struct grid_dim_spec {
	std::variant<repeat_track, grid_tracks> spec{};
	std::uint32_t size() const noexcept {
		if(auto* repeat = std::get_if<repeat_track>(&spec)) return repeat->count;
		return static_cast<std::uint32_t>(std::get<grid_tracks>(spec).heads.size());
	}
	const layout::track& operator[](std::size_t i) const noexcept {
		if(auto* repeat = std::get_if<repeat_track>(&spec)) return repeat->spec;
		return std::get<grid_tracks>(spec).heads[i];
	}
};

using elem_extent = math::vector2<grid_capture_size>;

constexpr math::based_section<unsigned> find_largest_non_overlapping_section_1d(
	math::section<unsigned> self,
	math::section<unsigned> obstacle) noexcept{


	const auto left_len = (obstacle.from > self.from) ? (obstacle.from - self.from) : 0;


	const auto right_len = (self.to > obstacle.to) ? (self.to - obstacle.to) : 0;



	if(left_len >= right_len){
		return {self.from, left_len};
	} else{
		return {obstacle.to, right_len};
	}
}


struct cell_grid_state {
	math::rect_ortho<unsigned> actual{};
};

void generate_layouts(
	mr::heap_vector<cell_grid_state>& storage,
	std::span<const cell_adaptor<grid_cell>> elements,
	const math::usize2 grid_size
){
	storage.resize(std::ranges::size(elements));
	std::ranges::transform(
		elements, storage.begin(), [&](const  cell_adaptor<grid_cell>& elem){
			static constexpr auto calculate_span = [](
				const grid_capture_size& cap,
				unsigned dim_size) -> math::based_section<unsigned>{
				unsigned start = 0, length = 0;
				switch(cap.type){
				case grid_extent_type::src_extent : start = cap.desc[0];
					length = cap.desc[1];
					break;
				case grid_extent_type::src_dst : start = cap.desc[0];
					length = (cap.desc[1] > cap.desc[0]) ? (cap.desc[1] - cap.desc[0]) : 0;
					break;
				case grid_extent_type::margin : start = cap.desc[0];
					if(dim_size > static_cast<unsigned>(cap.desc[0] + cap.desc[1])){
						length = dim_size - cap.desc[0] - cap.desc[1];
					}
					break;
				case grid_extent_type::dst_extent : length = cap.desc[1];
					if(dim_size > static_cast<unsigned>(cap.desc[0] + cap.desc[1])){
						start = dim_size - cap.desc[0] - cap.desc[1];
					}
					break;
				}

				if(start > dim_size) start = dim_size;
				if(start + length > dim_size){
					length = dim_size - start;
				}
				return {start, length};
			};

			if(elem.element->is_collapsed()) return cell_grid_state{};
			auto [x_start, x_len] = calculate_span(elem.cell.extent.x, grid_size.x);
			auto [y_start, y_len] = calculate_span(elem.cell.extent.y, grid_size.y);

			return cell_grid_state{
					math::rect_ortho{tags::unchecked, x_start, y_start, x_len, y_len}
				};
		});

	const auto beg = storage.begin();
	const auto end = storage.end();
	for(auto cur_itr = beg; cur_itr != end; ++cur_itr){
		auto& current = *cur_itr;
		auto& current_rect = current.actual;

		if(current_rect.is_zero_area()){
			continue;
		}

		const elem_extent& elem_spec = elements[std::ranges::distance(beg, cur_itr)].cell.extent;
		for(auto obstacle_itr = beg; obstacle_itr != cur_itr; ++obstacle_itr){
			const auto& placed_rect = obstacle_itr->actual;

			if(current_rect.overlap_exclusive(placed_rect)){

				const bool x_overlaps = current_rect.get_src_x() < placed_rect.get_end_x() && current_rect.get_end_x() >
					placed_rect.get_src_x();
				const bool y_overlaps = current_rect.get_src_y() < placed_rect.get_end_y() && current_rect.get_end_y() >
					placed_rect.get_src_y();


				if((x_overlaps && elem_spec.x.fall == fallback_strategy::hide) ||
					(y_overlaps && elem_spec.y.fall == fallback_strategy::hide)){
					current_rect.set_size(0, 0);
					break;
					}

				if(x_overlaps && !y_overlaps){

					auto [new_x, new_w] = find_largest_non_overlapping_section_1d(
						{current_rect.get_src_x(), current_rect.get_end_x()},
						{placed_rect.get_src_x(), placed_rect.get_end_x()}
					);
					current_rect.src.x = new_x;
					current_rect.set_width(new_w);
				} else if(y_overlaps && !x_overlaps){

					auto [new_y, new_h] = find_largest_non_overlapping_section_1d(
						{current_rect.get_src_y(), current_rect.get_end_y()},
						{placed_rect.get_src_y(), placed_rect.get_end_y()}
					);
					current_rect.src.y = new_y;
					current_rect.set_height(new_h);
				} else{

					current_rect = math::rect::find_largest_non_edge_exclusive_intersecting_rect<true>(
						current_rect, placed_rect);
				}

				if(current_rect.is_zero_area()){
					break;
				}
			}
		}
	}
}

export struct grid : universal_group<grid_cell>{
private:
	math::vector2<grid_dim_spec> extent_spec_{};
	mr::heap_vector<cell_grid_state> occupancy_{get_heap_allocator<cell_grid_state>()};
	math::vec2 gap_{};

protected:
	virtual void describe(layout::track_layout& result, layout::constraints limits, bool arrange){
		auto build = [](const grid_dim_spec& spec, std::vector<layout::track>& tracks){
			tracks.reserve(spec.size());
			for(std::uint32_t i=0;i<spec.size();++i) tracks.push_back(spec[i]);
			if(!tracks.empty()) tracks.front().pad.pre = tracks.back().pad.post = 0;
		};
		build(extent_spec_.x,result.columns);
		build(extent_spec_.y,result.rows);
		// Cell spans are mutable after insertion. Rebuild once per layout pass,
		// never from on_element_add while a caller is still configuring a cell.
		generate_layouts(occupancy_,cells_,grid_extent());
		for(std::size_t i=0;i<cells_.size();++i){
			auto& slot = cells_[i];
			const auto& area = occupancy_[i].actual;
			if(arrange) slot.element->set_layout_excluded(area.is_zero_area());
			if(!area.is_zero_area()) result.children.push_back({slot.element,&slot.cell,&slot.allocated_region,
				{area.get_src_x(),area.get_end_x()-area.get_src_x()},
				{area.get_src_y(),area.get_end_y()-area.get_src_y()}});
		}
	}

	math::vec2 compute(layout::constraints limits, bool arrange){
		layout::track_layout result;
		result.gap = gap_;
		result.children.reserve(cells_.size());
		describe(result,limits,arrange);
		return result.run(*this,limits,arrange,is_pos_smooth());
	}
	void invalidate(){ invalidate_layout_content(); }

public:
	grid(scene& s, elem* parent) : universal_group(s,parent){}
	grid(scene& s, elem* parent, math::vector2<grid_dim_spec> spec)
		: universal_group(s,parent), extent_spec_(std::move(spec)){}
	void set_extent_spec(math::vector2<grid_dim_spec> spec){
		extent_spec_ = std::move(spec);
		invalidate();
	}
	[[nodiscard]] math::usize2 grid_extent() const noexcept {
		return {extent_spec_.x.size(),extent_spec_.y.size()};
	}
	void set_gap(math::vec2 value){ if(util::try_modify(gap_,value)) invalidate(); }
	void layout_elem() override {
		compute(content_extent(),true);
		universal_group::layout_elem();
	}
	std::optional<math::vec2> pre_acquire_size_impl(layout::constraints limits) override {
		return compute(limits,false);
	}
};

export struct uniform_grid : universal_group<layout::basic_cell> {
	using universal_group::universal_group;
	void set_gap(math::vec2 value){ if(util::try_modify(gap_,value)) invalidate_layout_content(); }
	void set_min_item_width(float value){ min_width_ = std::max(1.f,value); columns_ = 0; fixed_ = false; invalidate_layout_content(); }
	void set_columns(std::size_t value){ columns_ = value; invalidate_layout_content(); }
	void set_item_aspect_ratio(float value){ ratio_ = std::max(.001f,value); height_.reset(); invalidate_layout_content(); }
	void set_item_height(float value){ height_ = std::max(0.f,value); invalidate_layout_content(); }
	void set_item_width(float value){ set_min_item_width(value); fixed_ = true; }
	void layout_elem() override {
		compute(content_extent(),true);
		universal_group::layout_elem();
	}
	std::optional<math::vec2> pre_acquire_size_impl(layout::constraints limits) override {
		return compute(limits,false);
	}
private:
	math::vec2 gap_{};
	float min_width_{96}, ratio_{1};
	bool fixed_{};
	std::optional<float> height_;
	std::size_t columns_{};
	math::vec2 compute(layout::constraints limits, bool arrange){
		layout::track_layout result;
		result.gap = gap_;
		result.children.reserve(cells_.size());
		const auto available = limits.potential_extent();
		const auto scale = get_scaling();
		const float gap = result.gap.x * scale.x;
		const float w = min_width_ * scale.x;
		const auto n = columns_ ? columns_ : std::isfinite(available.x) && w+gap>0 ?
			std::max<std::size_t>(1,static_cast<std::size_t>((available.x+gap)/(w+gap))) : 1;
		const float width = fixed_ || !std::isfinite(available.x) ? w : std::fdim(available.x,gap*(n-1))/static_cast<float>(n);
		std::size_t index{};
		for(auto& slot : cells_){
			if(slot.element->is_collapsed()) continue;
			if(index % n == 0) result.rows.push_back({height_ ? layout::fixed(*height_) :
				layout::fixed(scale.y > 0 ? width/ratio_/scale.y : 0)});
			result.children.push_back({slot.element,&slot.cell,&slot.allocated_region,{index%n},{index/n}});
			++index;
		}
		if(index) result.columns.resize(n,{layout::fixed(scale.x > 0 ? width/scale.x : 0)});
		return result.run(*this,limits,arrange,is_pos_smooth());
	}
};
}
