module;

#ifndef XRGUI_FUCK_MSVC_INCLUDE_CPP_HEADER_IN_MODULE
#include <gch/small_vector.hpp>
#endif

module mo_yanxi.gui.elem.sequence;

#ifdef XRGUI_FUCK_MSVC_INCLUDE_CPP_HEADER_IN_MODULE
import <gch/small_vector.hpp>;
#endif

namespace mo_yanxi::gui{

sequence::entry sequence::measure_item(adaptor_type& slot, math::vec2 available) const {
	const auto [cross, main] = layout::get_vec_ptr(get_direction());
	auto& e = *slot.element;
	const auto& cell = slot.cell;
	const auto margin = cell.margin.extent()*get_scaling();
	const float scale = get_scaling().*main;
	const auto inner = available.copy().fdim(margin);
	const auto spec = cell.size;
	const bool stretch = !wrap_ && cell.align_self.value_or(alignment_) == layout::item_align::stretch;
	const auto aspect = layout::size_source::aspect;
	if(spec.source == aspect && cell.cross.source == aspect) throw layout::illegal_layout{"cyclic aspect"};
	float other = stretch ? inner.*cross : layout::pending_size;
	if(!cell.cross.pending() && cell.cross.source != aspect)
		other = cell.cross.resolve(get_scaling().*cross,other,inner.*cross,layout::pending_size);
	float natural{};
	if(spec.pending() || (spec.source == layout::size_source::relative && !std::isfinite(inner.*main)) ||
		(spec.source == aspect && !std::isfinite(other))){
		layout::constraints bounds;
		bounds.set_cross(get_direction(), other);
		const auto desired = e.pre_acquire_size(bounds).value_or(e.extent_raw().get_minimum_size());
		natural = desired.*main;
		if(!std::isfinite(other)) other = desired.*cross;
	}
	const auto lo = e.extent_raw().get_minimum_size().*main;
	const auto hi = e.extent_raw().get_maximum_size().*main;
	const float basis = spec.resolve(scale, natural, inner.*main, other);
	return {&slot, {basis+margin.*main, {lo+margin.*main,hi+margin.*main},spec.growth,spec.contraction},
	        cell.pad.pre*scale, cell.pad.post*scale};
}

math::vec2 sequence::flow(layout::constraints limits, bool arrange){
	using namespace layout;
	const auto policy = get_direction();
	const auto [cross,main] = get_vec_ptr(policy);
	const auto [cross_pending,main_pending] = get_vec_ptr<bool>(policy);
	const auto available = limits.potential_extent();
	const auto loose = limits.get_pending();
	const float gap = gap_ * get_scaling().*main;
	const float line_gap = line_gap_ * get_scaling().*cross;
	gch::small_vector<entry, 16, mr::unvs_allocator<entry>> buffer;
	buffer.reserve(cells_.size()+1);
	for(auto& slot : cells_) if(!slot.element->is_collapsed()) buffer.push_back(measure_item(slot,available));
	std::span<entry> entries{buffer.data(),buffer.size()};
	select_entries(entries,available,gap,arrange);

	struct line { std::size_t begin,end; float thickness; distribution alignment; };
	gch::small_vector<line,4,mr::unvs_allocator<line>> lines;
	gch::small_vector<allocation_item,16,mr::unvs_allocator<allocation_item>> sizes;
	sizes.reserve(entries.size());
	for(const auto& item : entries) sizes.push_back(item.main);

	math::vec2 desired{};
	for(std::size_t start=0; start<entries.size(); ){
		float spaces{}, natural{}, minimum{};
		std::size_t end = start;
		for(; end<entries.size(); ++end){
			const auto& current = entries[end];
			const float extra = end == start ? 0 : entries[end-1].after + gap + current.before;
			if(end != start && wrap_ && (entries[end-1].slot->cell.end_line ||
				minimum + extra + current.main.minimum() > available.*main + .001f)) break;
			spaces += extra;
			natural += extra + current.main.natural();
			minimum += extra + current.main.minimum();
		}
		auto items = std::span<allocation_item>{sizes.data()+start,end-start};
		float target = available.*main;
		if(loose.*main_pending && !wrap_) target = std::min(target,natural);
		const auto result = allocate(items,std::fdim(target,spaces));
		float thickness{};
		for(auto i=start; i<end; ++i){
			auto& item = entries[i];
			const auto& c = item.slot->cell;
			auto& e = *item.slot->element;
			const auto margin = c.margin.extent()*get_scaling();
			const float inner_main = std::fdim(sizes[i].length,margin.*main);
			const bool stretch = c.align_self.value_or(alignment_) == item_align::stretch;
			float measured{};
			if(c.cross.pending() && (wrap_ || loose.*cross_pending || !stretch)){
				constraints bounds;
				bounds.set_main(policy,inner_main);
				measured = e.pre_acquire_size(bounds).value_or(e.extent_raw().get_minimum_size()).*cross;
			}
			const auto& raw = e.extent_raw();
			item.cross = std::clamp(c.cross.resolve(get_scaling().*cross,measured,available.*cross,inner_main),
				raw.get_minimum_size().*cross,raw.get_maximum_size().*cross) + margin.*cross;
			thickness = std::max(thickness,item.cross);
		}
		if(!wrap_ && !loose.*cross_pending) thickness = available.*cross;
		const auto mode = end == entries.size() ? last_justify_.value_or(justify_) : justify_;
		lines.push_back({start,end,thickness,distribute(mode,result.spare,end-start)});
		desired.*main = std::max(desired.*main,result.used + spaces);
		desired.*cross += thickness + (start ? line_gap : 0);
		start = end;
	}
	if(sizing_ == sizing::prefer) desired.max(get_prefer_content_extent().value_or(math::vec2{}));
	desired = limits.clamp(desired);
	if(!arrange) return desired;

	float across = reverse_ ? desired.*cross : 0.f;
	for(auto& band : lines){
		if(reverse_) across -= band.thickness;
		float cursor = band.alignment.offset;
		for(auto i=band.begin; i<band.end; ++i){
			auto& item = entries[i];
			auto& c = item.slot->cell;
			auto& e = *item.slot->element;
			if(i != band.begin) cursor += entries[i-1].after + item.before + gap + band.alignment.gap;
			const auto alignment = c.align_self.value_or(alignment_);
			math::vec2 origin{}, extent{};
			extent.*main = sizes[i].length;
			extent.*cross = alignment == item_align::stretch && c.cross.pending() ? band.thickness : item.cross;
			const float spare = band.thickness - extent.*cross;
			origin.*main = cursor;
			origin.*cross = across + (alignment == item_align::center ? spare/2 : alignment == item_align::end ? spare : 0);
			c.allocated_region = {tags::from_extent,origin,extent};
			item.slot->apply(*this);
			if(!is_pos_smooth()) c.update_relative_src(e,content_src_pos_abs());
			cursor += extent.*main;
		}
		across += reverse_ ? -line_gap : band.thickness + line_gap;
	}
	return desired;
}

std::optional<math::vec2> sequence::pre_acquire_size_impl(layout::constraints limits){
	return flow(limits,false);
}

void sequence::layout_elem(){
	elem::layout_elem();
	const auto bounds = clip_border_from(restriction_extent,border_extent());
	if(sizing_ != layout::sizing::assigned && !bounds.tight()){
		auto measure = bounds;
		const auto axis = wrap_ ? layout::transpose_layout(get_direction()) : get_direction();
		measure.set_cross(axis,content_extent().*layout::get_vec_ptr(axis).cross);
		resize(flow(measure,false) + border_extent(),propagate_mask::force_upper);
	}
	flow(content_extent(),true);
	refresh_overflowed_state_from_children();
}
}
