export module mo_yanxi.gui.elem.scaling_stack;

export import mo_yanxi.gui.elem.celled_group;
import std;
namespace mo_yanxi::gui{
	using stack_cell_adaptor = cell_adaptor<layout::scaled_cell>;

	export struct scaling_stack : celled_group<stack_cell_adaptor>{
		[[nodiscard]] inline scaling_stack(scene& scene, elem* parent)
			: universal_group<layout::scaled_cell>(scene, parent){
			
			layout_state.intercept_lower_to_isolated = true;
		}

		inline void layout_elem() override{
			for (adaptor_type& cell : cells_){
				layout_cell(cell);
			}

			universal_group::layout_elem();
		}

	protected:
		inline void layout_cell(adaptor_type& adaptor){
			if(adaptor.element->is_collapsed()) return;
			auto& cell = adaptor.cell;
			const auto bound = content_extent();
			const auto src = cell.region_scale.get_src() * bound;
			const auto available = cell.region_scale.extent() * bound;
			const auto scale = get_scaling();
			const auto margin = cell.margin.extent()*scale;
			auto size = cell.size.resolve(scale,{},available);
			if(cell.size.width.pending() || cell.size.height.pending()){
				const auto inner = available.copy().fdim(margin);
				const auto fixed = size.copy().fdim(margin);
				auto constraint = [](layout::axis_size spec, float total, float resolved){
					return spec.pending() || spec.source == layout::size_source::aspect ?
						layout::at_most(total) : layout::exact(resolved);
				};
				const layout::constraints bounds{constraint(cell.size.width,inner.x,fixed.x),
					constraint(cell.size.height,inner.y,fixed.y)};
				const auto natural = adaptor.element->pre_acquire_size(bounds).value_or(math::vec2{});
				size = cell.size.resolve(scale,natural+margin,available);
			}

			auto region = math::frect{tags::from_extent, src, size};

			region.src = align::transform_offset(adaptor.cell.region_align, bound, region);
			adaptor.cell.allocated_region = region;

			adaptor.apply(*this);
			if(!is_pos_smooth())adaptor.cell.update_relative_src(*adaptor.element, content_src_pos_abs());
		}
	};

	// Transform a complete logical subtree. The render transform is expressed
	// in absolute coordinates, while pointer transforms operate in content space.
	export struct fit_box : basic_group {
	private:
		layout::fit_mode mode_{layout::fit_mode::scale_down};
		align::pos anchor_{align::pos::center};
		float minimum_{}, factor_{1};
		math::vec2 offset_{};
		std::optional<math::vec2> design_;
		math::vec2 natural_size() {
			if(design_) return *design_;
			if(children_.empty() || front().is_collapsed()) return {};
			return front().pre_acquire_size({}).value_or(front().extent());
		}
	public:
		using basic_group::basic_group;
		using elem::transform_to_content_space;
		using elem::transform_from_content_space;
		void set_fit(layout::fit_mode mode, align::pos anchor = align::pos::center, float minimum = 0){
			mode_ = mode;
			anchor_ = anchor;
			minimum_ = std::clamp(minimum,0.f,1.f);
			notify_isolated_layout_changed();
		}
		void set_design_size(std::optional<math::vec2> value){
			design_ = value;
			notify_layout_changed(propagate_mask::upper | propagate_mask::force_upper);
		}
		elem& insert(std::size_t where,elem_ptr&& p) override {
			if(!children_.empty()) throw layout::illegal_layout{"fit_box accepts one subtree"};
			return basic_group::insert(where,std::move(p));
		}
		std::optional<math::vec2> pre_acquire_size_impl(layout::constraints limits) override {
			return limits.clamp(natural_size());
		}
		void layout_elem() override {
			elem::layout_elem();
			if(children_.empty() || front().is_collapsed()) return;
			auto& child = front();
			const auto size = natural_size();
			child.restriction_extent = size;
			child.resize(size,propagate_mask::lower);
			child.set_rel_pos({});
			child.update_abs_src(content_src_pos_abs());
			child.try_layout();
			factor_ = std::max({minimum_,.00001f,layout::fit_scale(mode_,child.extent(),content_extent())});
			offset_ = align::get_offset_of(anchor_,child.extent()*factor_,rect{tags::from_extent,{},content_extent()});
		}
		void transform_to_content_space(std::span<math::vec2> points) const noexcept override {
			elem::transform_to_content_space(points);
			for(auto& p : points) p = (p-offset_)/factor_;
		}
		void transform_from_content_space(std::span<math::vec2> points) const noexcept override {
			for(auto& p : points) p = p*factor_+offset_;
			elem::transform_from_content_space(points);
		}
		void record_draw_layer(draw_recorder& calls) const override {
			elem::record_draw_layer(calls);
			calls.push_call_enter(*this,[](const fit_box& s,const draw_call_param& p) static -> draw_call_param {
				const auto clip = s.content_bound_abs().intersection_with(p.draw_bound);
				const auto opacity = util::get_final_draw_opacity(s,p);
				if(opacity < 0 || clip.is_roughly_zero_area(.01f)) return {.current_subject=nullptr};
				const auto shift = s.offset_ + s.content_src_pos_abs()*(1.f-s.factor_);
				auto& r = s.renderer();
				r.push_scissor({clip});
				r.top_viewport().push_local_transform(math::mat3{}.idt().from_scaling(s.factor_).set_translation(shift));
				r.notify_viewport_changed();
				return {.current_subject=&s,
					.draw_bound=rect{tags::from_extent,(clip.get_src()-shift)/s.factor_,clip.extent()/s.factor_},
					.opacity_scl=opacity};
			});
			for(auto* child : exposed_children()) child->record_subtree(calls);
			calls.push_call_leave(*this,[](const fit_box& s,const draw_call_param&) static {
				auto& r = s.renderer();
				r.top_viewport().pop_local_transform();
				r.pop_scissor();
				r.notify_viewport_changed();
			});
		}
	};
}
