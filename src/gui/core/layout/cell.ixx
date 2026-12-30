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
		 * @brief Alignment inside the cell's allocated region when the child is
		 * smaller than the margin-clipped extent (e.g. clamped by max_extent).
		 */
		align::pos content_align{align::pos::center};

		/**
		 * @brief Per-cell scaling multiplied into the child's context scaling.
		 */
		vec2 scaling{1.f, 1.f};

		/**
		 * @brief Logical inset removed from the allocated region before the child is placed.
		 */
		align::spacing margin{};

		vec2 get_relative_src(const elem& child, const rect allocated_region) const noexcept{
			const auto scale = child.parent()->get_scaling();
			const auto inner = allocated_region.extent().fdim(margin.extent()*scale);
			return allocated_region.get_src() + margin.top_lft()*scale +
				align::get_offset_of(content_align, child.extent(), rect{tags::unchecked, inner});
		}

		void apply_to(const elem& group, elem& child, const rect allocated_region) const{
			child.set_scaling_for_layout(group.get_scaling() * scaling);
			const auto extent = allocated_region.extent().fdim(margin.extent()*group.get_scaling());
			child.resize_for_layout(extent);
			child.try_layout();
		}

		bool update_relative_src(elem& elem, const rect allocated_region, math::vec2 parent_content_src) const{
			const auto r1 = elem.set_rel_pos(get_relative_src(elem, allocated_region));
			const auto r2 = elem.update_abs_src(parent_content_src);
			return r1 || r2;
		}

		bool update_relative_src(elem& elem, const rect allocated_region, math::vec2 parent_content_src, float lerp_alpha) const{
			const auto r1 = elem.set_rel_pos(get_relative_src(elem, allocated_region), lerp_alpha);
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
		elem* element{};
		basic_cell* cell{};
		rect* allocated_region{};
		track_span x{};
		track_span y{};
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
			std::vector<float> naturals;
			float used{};
			interval region(track_span s) const {
				return {intervals[s.first].start,intervals[s.first+s.count-1].end};
			}
			float length(track_span s) const {
				const auto [a,b] = region(s);
				return b-a;
			}
		};

		axis_result solve(bool horizontal, constraints limits, math::vec2 scale, const axis_result* previous){
			auto& tracks = horizontal ? columns : rows;
			const auto axis = horizontal ? &math::vec2::x : &math::vec2::y;
			const auto other = horizontal ? &math::vec2::y : &math::vec2::x;
			const auto axis_c = horizontal ? limits.x : limits.y;
			const float available = axis_c.max;
			const float spacing = gap.*axis * scale.*axis;
			float reserved = tracks.empty() ? 0 : spacing*static_cast<float>(tracks.size()-1);
			std::vector<allocation_item> slots(tracks.size());
			std::vector<float> inferred_max(tracks.size(), 0.f);
			std::vector<bool> has_inferred_item(tracks.size(), false);
			for(std::size_t i=0; i<tracks.size(); ++i){
				const auto& t = tracks[i];
				reserved += t.pad.length()*scale.*axis;
				const auto t_lim = t.limits.scaled(scale.*axis);
				const auto s_lim = t.size.scaled_limits(scale.*axis);
				const float lo = std::max(t_lim.min, s_lim.min);
				const float hi = std::max(lo, std::min(t_lim.max, s_lim.max));
				slots[i] = {t.size.resolve_basis(scale.*axis, 0, available, layout::pending_size),
				            {lo, hi}, t.size.growth, t.size.contraction};
			}
			std::vector<float> child_naturals(children.size(), 0.f);
			for(bool spans : {false,true}) for(std::size_t idx = 0; idx < children.size(); ++idx){
				auto& child = children[idx];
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
				const auto child_min_scaled = e.min_extent_scaled().*axis;
				const auto child_max_scaled = e.max_extent_scaled().*axis;
				const auto spec_lim = spec.scaled_limits(scale.*axis);
				const float eff_min = std::max(child_min_scaled, spec_lim.min);
				const float eff_max = std::max(eff_min, std::min(child_max_scaled, spec_lim.max));
				const float minimum = eff_min + margin.*axis;
				const float maximum = std::isfinite(eff_max) ? eff_max + margin.*axis : pending_size;

				if(!infer && !count && spec.source != size_source::aspect && span.count == 1){
					if(spec.growth){
						range[0].bounds.min = std::max(range[0].bounds.min, std::min(range[0].bounds.max, minimum));
					}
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
					(spec.source == size_source::relative && !std::isfinite(available))){
					constraints c;
					if(horizontal) c.set_height(cross);
					else c.set_width(cross);
					natural = e.pre_acquire_size(c).value_or(e.min_extent_scaled()).*axis;
				}
				child_naturals[idx] = natural;
				const float basis_inner = !infer && count
					? natural
					: spec.resolve_basis(scale.*axis, natural, available, cross);
				const float required = spec_lim.clamp(basis_inner) + margin.*axis;
				if(!spans){
					auto& slot = range[0];
					if(infer){
						slot.grow = std::max(slot.grow,spec.growth);
						slot.shrink = std::max(slot.shrink,spec.contraction);
						if(!has_inferred_item[span.first]){
							has_inferred_item[span.first] = true;
							inferred_max[span.first] = maximum;
						} else {
							inferred_max[span.first] = std::max(inferred_max[span.first], maximum);
						}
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
			if(infer){
				for(std::size_t i=0; i<slots.size(); ++i){
					if(has_inferred_item[i] && std::isfinite(inferred_max[i])){
						slots[i].bounds.max = std::max(slots[i].bounds.min, std::min(slots[i].bounds.max, inferred_max[i]));
					}
				}
			}
			float natural_sum = reserved;
			for(const auto& a : slots) natural_sum += a.natural();
			const float target_outer = axis_c.clamp(natural_sum);
			const float target_inner = std::isfinite(target_outer) ? std::fdim(target_outer, reserved) : pending_size;
			const auto result = allocate(slots, target_inner);
			axis_result out;
			out.used = reserved+result.used;
			out.naturals = std::move(child_naturals);
			out.intervals.reserve(tracks.size());
			float cursor{};
			for(std::size_t i=0;i<slots.size();++i){
				cursor += tracks[i].pad.pre * scale.*axis;
				out.intervals.push_back({cursor,cursor+slots[i].length});
				cursor += slots[i].length + tracks[i].pad.post * scale.*axis + spacing;
			}
			return out;
		}

		math::vec2 run(elem& parent, constraints limits, bool arrange, bool smooth,
			align::pos alignment = align::pos::top_left, bool horizontal = true){
			const auto scale = parent.get_scaling();
			auto first = solve(horizontal, limits, scale, nullptr);
			auto second = solve(!horizontal, limits, scale, &first);
			const auto& xs = horizontal ? first : second;
			const auto& ys = horizontal ? second : first;
			const math::vec2 used{xs.used, ys.used};
			if(!arrange) return limits.clamp(used);
			const auto box = limits.clamp(used);
			const auto offset = align::get_offset_of(alignment, used, rect{tags::from_extent, {}, box});
			for(std::size_t idx = 0; idx < children.size(); ++idx){
				auto& child = children[idx];
				auto& cell = *child.cell;
				auto& e = *child.element;
				const auto x = xs.region(child.x), y = ys.region(child.y);
				math::vec2 pos = offset + math::vec2{x.start,y.start};
				math::vec2 size{x.end-x.start,y.end-y.start};
				if(auto* box_c = child.inferred){
					const auto space = size;
					const auto margin = cell.margin.extent()*scale;
					const auto inner = space.copy().fdim(margin);
					const math::vec2 natural{xs.naturals[idx], ys.naturals[idx]};
					const auto& spec = box_c->size;
					auto resolve_in_slot = [&](const axis_size& a, float scl, float nat, float avail_in, float other_in, float elem_max){
						float v = a.is_fill() || a.growth > 0.f
							? a.scaled_limits(scl).clamp(avail_in)
							: a.resolve(scl, nat, avail_in, other_in);
						return std::min(v, elem_max);
					};
					const auto emax = e.max_extent_scaled();
					float wx = resolve_in_slot(spec.width, scale.x, natural.x, inner.x, pending_size, emax.x);
					float wy = resolve_in_slot(spec.height, scale.y, natural.y, inner.y, wx, emax.y);
					if(spec.width.source == size_source::aspect){
						wx = resolve_in_slot(spec.width, scale.x, natural.x, inner.x, wy, emax.x);
					}
					const math::vec2 within = math::vec2{wx, wy} + margin;
					if((box_c->slot_align & align::pos::mask_x) != align::pos{}) size.x = std::min(size.x, within.x);
					if((box_c->slot_align & align::pos::mask_y) != align::pos{}) size.y = std::min(size.y, within.y);
					pos += align::get_offset_of(box_c->slot_align, size, rect{tags::from_extent, {}, space});
				}
				const rect region{tags::from_extent, pos, size};
				if(child.allocated_region) *child.allocated_region = region;
				cell.apply_to(parent, e, region);
				if(!smooth) cell.update_relative_src(e, region, parent.content_src_pos_abs());
			}
			return used;
		}
	};
}
