module mo_yanxi.gui.elem.table;
import std;

namespace mo_yanxi::gui {
math::vec2 table::compute(layout::constraints limits, bool arrange){
	layout::track_layout grid;
	grid.infer = true;
	grid.gap = gap_;
	const bool horizontal = get_direction() == layout::direction::horizontal;
	auto& across = horizontal ? grid.columns : grid.rows;
	grid.children.reserve(cells_.size());
	std::size_t column{},line{};
	auto include = [](std::vector<layout::track>& tracks, std::size_t i, float pre, float post){
		if(i >= tracks.size()) tracks.resize(i+1,{layout::fixed(0)});
		auto& pad = tracks[i].pad;
		pad.pre = std::max(pad.pre,pre);
		pad.post = std::max(pad.post,post);
	};
	for(auto& slot : cells_){
		auto& c = slot.cell;
		if(!slot.element->is_collapsed()){
			const auto x = horizontal ? column : line;
			const auto y = horizontal ? line : column;
			include(grid.columns,x,c.pad.left,c.pad.right);
			include(grid.rows,y,c.pad.top,c.pad.bottom);
			grid.children.push_back({slot.element,&c,&slot.allocated_region,{x},{y},&c});
			++column;
		}
		if(c.end_line && column){ column = 0; ++line; }
	}
	for(auto& child : grid.children) if(child.inferred->span_line){
		auto& span = horizontal ? child.x : child.y;
		span.count = across.size()-span.first;
	}
	return grid.run(*this,limits,arrange,is_pos_smooth(),entire_align_,horizontal);
}
}
