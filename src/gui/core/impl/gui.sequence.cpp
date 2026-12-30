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
	const bool stretch = !wrap_ && (cell.align_self.value_or(alignment_) == layout::item_align::stretch || cell.cross.is_fill());
	const auto aspect = layout::size_source::aspect;
	if(spec.source == aspect && cell.cross.source == aspect) throw layout::illegal_layout{"cyclic aspect"};
	float other = stretch ? inner.*cross : layout::pending_size;
	if(!cell.cross.pending() && cell.cross.source != aspect)
		other = cell.cross.resolve(get_scaling().*cross, other, inner.*cross, layout::pending_size);
	float natural{};
	if(spec.pending() || (spec.source == layout::size_source::relative && !std::isfinite(inner.*main)) ||
		(spec.source == aspect && !std::isfinite(other))){
		layout::constraints bounds;
		bounds.set_cross(get_direction(), other);
		const auto desired = e.pre_acquire_size(bounds).value_or(e.min_extent_scaled());
		natural = desired.*main;
		if(!std::isfinite(other)) other = desired.*cross;
	}
	const auto spec_lim = spec.scaled_limits(scale);
	const float lo = std::max(e.min_extent_scaled().*main, spec_lim.min);
	const float hi = std::max(lo, std::min(e.max_extent_scaled().*main, spec_lim.max));
	const float basis = spec.resolve_basis(scale, natural, inner.*main, other);
	return {&slot, {basis + margin.*main, {lo + margin.*main, std::isfinite(hi) ? hi + margin.*main : layout::pending_size},
	        spec.growth, spec.contraction},
	        cell.pad.pre*scale, cell.pad.post*scale};
}

math::vec2 sequence::flow(layout::constraints limits, bool arrange){
	using namespace layout;
	const auto policy = get_direction();
	const auto [cross,main] = get_vec_ptr(policy);
	const auto [cross_pending,main_pending] = get_vec_ptr<bool>(policy);
	const auto main_c = policy == direction::horizontal ? limits.x : limits.y;
	const auto cross_c = policy == direction::horizontal ? limits.y : limits.x;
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
		const float target_outer = main_c.clamp(natural);
		const float target_inner = std::isfinite(target_outer) ? std::fdim(target_outer, spaces) : pending_size;
		const auto result = allocate(items, target_inner);
		float thickness{};
		for(auto i=start; i<end; ++i){
			auto& item = entries[i];
			const auto& c = item.slot->cell;
			auto& e = *item.slot->element;
			const auto margin = c.margin.extent()*get_scaling();
			const float inner_main = std::fdim(sizes[i].length,margin.*main);
			const bool stretch = c.align_self.value_or(alignment_) == item_align::stretch;
			float measured{};
			if((c.cross.pending() || c.cross.is_fill()) && (wrap_ || loose.*cross_pending || !stretch)){
				constraints bounds;
				bounds.set_main(policy,inner_main);
				measured = e.pre_acquire_size(bounds).value_or(e.min_extent_scaled()).*cross;
			}
			const float cross_avail = std::isfinite(available.*cross) ? std::fdim(available.*cross, margin.*cross) : pending_size;
			const float cross_val = c.cross.resolve(get_scaling().*cross, measured, cross_avail, inner_main);
			item.cross = std::clamp(cross_val, e.min_extent_scaled().*cross, e.max_extent_scaled().*cross) + margin.*cross;
			thickness = std::max(thickness,item.cross);
		}
		if(!wrap_){
			thickness = cross_c.clamp(thickness);
		}
		const auto mode = end == entries.size() ? last_justify_.value_or(justify_) : justify_;
		lines.push_back({start,end,thickness,distribute(mode,result.spare,end-start)});
		desired.*main = std::max(desired.*main,result.used + spaces);
		desired.*cross += thickness + (start ? line_gap : 0);
		start = end;
	}
	desired = limits.clamp(desired);
	if(!arrange) return desired;

	float across = reverse_ ? desired.*cross : 0.f;
	for(auto& band : lines){
		if(reverse_) across -= band.thickness;
		float cursor = band.alignment.offset;
		for(auto i=band.begin; i<band.end; ++i){
			auto& item = entries[i];
			auto& c = item.slot->cell;
			if(i != band.begin) cursor += entries[i-1].after + item.before + gap + band.alignment.gap;
			const auto alignment = c.align_self.value_or(alignment_);
			math::vec2 origin{}, extent{};
			extent.*main = sizes[i].length;
			extent.*cross = ((alignment == item_align::stretch && c.cross.pending()) || c.cross.is_fill())
				? band.thickness : item.cross;
			const float spare = band.thickness - extent.*cross;
			origin.*main = cursor;
			origin.*cross = across + (alignment == item_align::center ? spare/2 : alignment == item_align::end ? spare : 0);
			item.slot->allocated_region = {tags::from_extent,origin,extent};
			item.slot->apply(*this);
			if(!is_pos_smooth()) item.slot->update_relative_src(content_src_pos_abs());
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
	flow(content_extent(),true);
	refresh_overflowed_state_from_children();
}
}
