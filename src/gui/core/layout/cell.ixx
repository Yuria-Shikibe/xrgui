//

//

export module mo_yanxi.gui.layout.cell;

export import mo_yanxi.gui.infrastructure;
export import mo_yanxi.gui.layout.policies;

export import mo_yanxi.math.rect_ortho;
export import align;

import mo_yanxi.math;
import std;

namespace mo_yanxi::gui::layout{
	export
	/**
	 * @brief Base metadata shared by every container cell.
	 *
	 * A cell is not an element. It belongs to the parent container and describes
	 * how that parent should allocate, scale, margin, align, and place the child
	 * element during layout.
	 */
	struct basic_cell{
		/**
		 * @brief Parent-content-relative rectangle assigned to the child.
		 */
		rect allocated_region{};

		/**
		 * @brief Alignment inside `allocated_region` when the child is smaller
		 * than the cell's margin-clipped extent.
		 */
		align::pos content_align{align::pos::center};

		/**
		 * @brief Per-cell scaling multiplied into the child's context scaling.
		 */
		vec2 scaling{1.f, 1.f};

		/**
		 * @brief Space removed from `allocated_region` before the child is placed.
		 */
		align::spacing margin{};

		vec2 get_relative_src(const elem& child) const noexcept{
			const auto scale = child.parent()->get_scaling();
			const auto inner = allocated_region.extent().fdim(margin.extent()*scale);
			return allocated_region.get_src() + margin.top_lft()*scale +
				align::get_offset_of(content_align, child.extent(), rect{tags::unchecked, inner});
		}

		void apply_to(const elem& group, elem& child) const{
			child.set_scaling(group.get_scaling() * scaling);
			const auto extent = allocated_region.extent().fdim(margin.extent()*group.get_scaling());
			child.restriction_extent = extent;
			child.resize(extent, propagate_mask::lower);
			child.assign_prefer_extent(extent);
			child.try_layout();
		}

		bool update_relative_src(elem& elem, math::vec2 parent_content_src) const{
			const auto r1 = elem.set_rel_pos(get_relative_src(elem));
			const auto r2 = elem.update_abs_src(parent_content_src);
			return r1 || r2;
		}

		bool update_relative_src(elem& elem, math::vec2 parent_content_src, float lerp_alpha) const{
			const auto r1 = elem.set_rel_pos(get_relative_src(elem), lerp_alpha);
			const auto r2 = elem.update_abs_src(parent_content_src);
			return r1 || r2;
		}

	};

	export struct scaled_cell : basic_cell {
		rect region_scale{0.f,0.f,1.f,1.f};
		align::pos region_align{align::pos::top_left};
		extent_spec size{relative(1),relative(1)};
		scaled_cell& anchor(align::pos a) noexcept {
			region_align = content_align = a;
			return *this;
		}
		scaled_cell& width(axis_size s) noexcept { size.width = s; return *this; }
		scaled_cell& height(axis_size s) noexcept { size.height = s; return *this; }
		scaled_cell& inset(align::spacing p) noexcept { margin = p; return *this; }
		scaled_cell& inset(float p) noexcept { margin.set(p); return *this; }
	};

	export struct linear_cell : basic_cell {
		axis_size size{content()};
		axis_size cross{content()};
		align::padding1d<float> pad{};
		std::optional<item_align> align_self{};
		bool end_line{};

		auto& set_size(axis_size s) noexcept { size = s; return *this; }
		auto& set_size(float n) noexcept { return set_size(fixed(n)); }
		auto& set_cross_size(axis_size s) noexcept { cross = s; return *this; }
		auto& fit_content() noexcept { return set_size(content()); }
		auto& fill(float weight = 1) noexcept { return set_size(layout::fill(weight)); }
		auto& set_pad(align::padding1d<float> p) noexcept { pad = p; return *this; }
		auto& set_end_line(bool b = true) noexcept { end_line = b; return *this; }
	};

	export struct box_cell : basic_cell {
		extent_spec size{};
		align::spacing pad{};
		align::pos slot_align{align::pos::center};
		bool end_line{}, span_line{};

		auto& set_size(vec2 n) noexcept { size = {fixed(n.x), fixed(n.y)}; return *this; }
		auto& set_size(float n) noexcept { return set_size(vec2{n,n}); }
		auto& set_end_line(bool b = true) noexcept { end_line = b; return *this; }
		auto& set_pad(align::spacing p) noexcept { pad = p; return *this; }
		auto& set_pad(float n) noexcept { pad.set(n); return *this; }
		auto& width(axis_size s) noexcept { size.width = s; return *this; }
		auto& height(axis_size s) noexcept { size.height = s; return *this; }
		auto& set_width(float n) noexcept { return width(fixed(n)); }
		auto& set_height(float n) noexcept { return height(fixed(n)); }
		auto& fit_content(math::bool2 axes = {true,true}) noexcept {
			if(axes.x) size.width = content();
			if(axes.y) size.height = content();
			return *this;
		}
	};

	// Both explicit grids and inferred tables reduce to these tracks and spans.
	export struct track {
		axis_size size{content()};
		align::padding1d<float> pad{};
		axis_constraint limits{};
	};
	export struct track_span { std::size_t first{}, count{1}; };
	export struct track_child {
		elem* element;
		basic_cell* cell;
		track_span x, y;
		box_cell* inferred{};
	};
	export struct track_layout {
		std::vector<track> columns, rows;
		std::vector<track_child> children;
		math::vec2 gap{};
		bool infer{};

		struct interval { float start{}, end{}; };
		struct axis_result {
			std::vector<interval> intervals;
			float used{};
			interval region(track_span s) const {
				return {intervals[s.first].start,intervals[s.first+s.count-1].end};
			}
			float length(track_span s) const {
				const auto [a,b] = region(s);
				return b-a;
			}
		};

		axis_result solve(bool horizontal, math::vec2 available, math::vec2 scale, const axis_result* previous){
			auto& tracks = horizontal ? columns : rows;
			const auto axis = horizontal ? &math::vec2::x : &math::vec2::y;
			const auto other = horizontal ? &math::vec2::y : &math::vec2::x;
			const float spacing = gap.*axis * scale.*axis;
			float reserved = tracks.empty() ? 0 : spacing*static_cast<float>(tracks.size()-1);
			std::vector<allocation_item> slots(tracks.size());
			for(std::size_t i=0; i<tracks.size(); ++i){
				const auto& t = tracks[i];
				reserved += t.pad.length()*scale.*axis;
				slots[i] = {t.size.resolve(scale.*axis,0,available.*axis,layout::pending_size),
				            t.limits,t.size.growth,t.size.contraction};
			}
			for(bool spans : {false,true}) for(auto& child : children){
				auto span = horizontal ? child.x : child.y;
				if((span.count>1) != spans) continue;
				auto reverse = horizontal ? child.y : child.x;
				auto& e = *child.element;
				const auto margin = child.cell->margin.extent()*scale;
				auto spec = tracks[span.first].size;
				if(child.inferred) spec = horizontal ? child.inferred->size.width : child.inferred->size.height;
				auto range = std::span<allocation_item>(slots).subspan(span.first,span.count);
				auto participating = std::span<track>(tracks).subspan(span.first,span.count);
				const auto is_content = [](const track& t){return t.size.pending();};
				const auto count = std::ranges::count_if(participating,is_content);
				if(!infer && !count && spec.source != size_source::aspect && span.count == 1){
					if(spec.growth) range[0].bounds.min = std::max(range[0].bounds.min,
						std::min(range[0].bounds.max,e.extent_raw().get_minimum_size().*axis + margin.*axis));
					continue;
				}
				float cross = previous ? std::fdim(previous->length(reverse),margin.*other) : pending_size;
				if(!previous && child.inferred){
					const auto opp = horizontal ? child.inferred->size.height : child.inferred->size.width;
					if(opp.source == size_source::fixed && !opp.growth) cross = opp.value*scale.*other;
					if(opp.source == size_source::aspect && spec.source == size_source::aspect)
						throw illegal_layout{"cyclic aspect"};
				}
				float natural{};
				if(count || spec.pending() || (spec.source == size_source::aspect && !std::isfinite(cross)) ||
					(spec.source == size_source::relative && !std::isfinite(available.*axis))){
					constraints c;
					if(horizontal) c.set_height(cross);
					else c.set_width(cross);
					natural = e.pre_acquire_size(c).value_or(e.extent_raw().get_minimum_size()).*axis;
				}
				const float required = (!infer && count ? natural :
					spec.resolve(scale.*axis,natural,available.*axis,cross)) + margin.*axis;
				const float minimum = e.extent_raw().get_minimum_size().*axis + margin.*axis;
				if(!spans){
					auto& slot = range[0];
					if(infer){
						slot.grow = std::max(slot.grow,spec.growth);
						slot.shrink = std::max(slot.shrink,spec.contraction);
					}
					slot.bounds.min = std::max(slot.bounds.min,std::min(minimum,slot.bounds.max));
					slot.basis = std::max(slot.basis,required);
				} else {
					float captured = spacing * static_cast<float>(span.count-1);
					for(std::size_t i=0;i<span.count;++i){
						captured += range[i].natural();
						if(i) captured += (participating[i-1].pad.post+participating[i].pad.pre)*scale.*axis;
					}
					float deficit = std::fdim(std::max(minimum,required),captured);
					for(bool flexible : {false,true}){
						if(deficit <= 0) break;
						auto eligible = [&](const track& t){
							const auto i = &t - participating.data();
							return flexible ? range[i].grow > 0 : is_content(t) || (infer && range[i].grow == 0);
						};
						auto n = std::ranges::count_if(participating,eligible);
						for(std::size_t i=0;i<span.count && n;++i){
							if(!eligible(participating[i])) continue;
							auto& a = range[i];
							const float extra = std::min(deficit/static_cast<float>(n--),std::fdim(a.bounds.max,a.natural()));
							a.basis = a.natural()+extra;
							deficit -= extra;
						}
					}
				}
			}
			const auto result = allocate(slots,std::fdim(available.*axis,reserved));
			axis_result out;
			out.used = reserved+result.used;
			out.intervals.reserve(tracks.size());
			float cursor{};
			for(std::size_t i=0;i<slots.size();++i){
				cursor += tracks[i].pad.pre * scale.*axis;
				out.intervals.push_back({cursor,cursor+slots[i].length});
				cursor += slots[i].length + tracks[i].pad.post * scale.*axis + spacing;
			}
			return out;
		}

		math::vec2 run(elem& parent, math::vec2 available, bool arrange, bool smooth,
			align::pos alignment = align::pos::top_left, bool horizontal = true){
			const auto scale = parent.get_scaling();
			auto first = solve(horizontal,available,scale,nullptr);
			auto second = solve(!horizontal,available,scale,&first);
			const auto& xs = horizontal ? first : second;
			const auto& ys = horizontal ? second : first;
			const math::vec2 used{xs.used,ys.used};
			if(!arrange) return used;
			const auto offset = align::get_offset_of(alignment,used,rect{tags::from_extent,{},available});
			for(auto& child : children){
				auto& cell = *child.cell;
				auto& e = *child.element;
				const auto x = xs.region(child.x), y = ys.region(child.y);
				math::vec2 pos = offset + math::vec2{x.start,y.start};
				math::vec2 size{x.end-x.start,y.end-y.start};
				if(auto* box = child.inferred){
					const auto space = size;
					const auto margin = cell.margin.extent()*scale;
					auto spec = box->size;
					auto in_slot = [](axis_size a){
						return a.growth ? content() : a;
					};
					spec.width = in_slot(spec.width);
					spec.height = in_slot(spec.height);
					const auto inner = space.copy().fdim(margin);
					const auto within = spec.resolve(scale,inner,available) + margin;
					if((box->slot_align & align::pos::mask_x) != align::pos{}) size.x = std::min(size.x,within.x);
					if((box->slot_align & align::pos::mask_y) != align::pos{}) size.y = std::min(size.y,within.y);
					pos += align::get_offset_of(box->slot_align,size,rect{tags::from_extent,{},space});
				}
				cell.allocated_region = {tags::from_extent,pos,size};
				cell.apply_to(parent,e);
				if(!smooth) cell.update_relative_src(e,parent.content_src_pos_abs());
			}
			return used;
		}
	};
}
