export module mo_yanxi.gui.elem.overflow_sequence;

import mo_yanxi.gui.elem.sequence;
import std;
import mo_yanxi.gui.action.elem;

namespace mo_yanxi::gui {

export
template <typename Elem, typename Cell>
struct overflow_sequence_create_result{
	Elem& elem;
	Cell& cell;
};

export
struct overflow_sequence : sequence {
private:
	std::size_t split_index_{0};
	

	elem_ptr overflow_elem_{};
	cell_adaptor<layout::linear_cell> overflow_cell_{};


	mr::heap_vector<elem*> exposed_children_{get_heap_allocator<elem*>()};
	mr::heap_vector<elem*> old_exposed_children_{get_heap_allocator<elem*>()};

	bool is_overflowed_{false};
	bool requires_scissor_{false};

public:
	[[nodiscard]] overflow_sequence(scene& scene, elem* parent)
		: sequence(scene, parent){
		set_sizing(layout::sizing::assigned);
	}
protected:

	void notify_and_remove_exposed(elem* target) {
		if (!target) return;

		auto it = std::ranges::find(exposed_children_, target);
		if (it != exposed_children_.end()) {

			target->on_display_state_changed(false, false);


			exposed_children_.erase(it);
		}
	}

public:
	void erase_afterward(std::size_t where) override {
		if (where < cells_.size()) {
			notify_and_remove_exposed(cells_[where].element);
		}
		sequence::erase_afterward(where);
	}

	void erase_instantly(std::size_t where) override {
		if (where < cells_.size()) {
			notify_and_remove_exposed(cells_[where].element);
		}
		sequence::erase_instantly(where);
	}

	elem_ptr exchange(std::size_t where, elem_ptr&& elem, bool force_isolated_notify) override {
		if (where < cells_.size()) {
			notify_and_remove_exposed(cells_[where].element);
		}
		return sequence::exchange(where, std::move(elem), force_isolated_notify);
	}


	void set_split_index(std::size_t index) {
		if (util::try_modify(split_index_, index)) {
			notify_isolated_layout_changed();
		}
	}

	void set_overflow_elem(elem_ptr&& elem) {

		if(overflow_elem_) notify_and_remove_exposed(overflow_elem_.get());
		overflow_elem_ = std::move(elem);
		if (overflow_elem_) {
			overflow_elem_->set_parent(this);
			overflow_elem_->update_abs_src(content_src_pos_abs());
			overflow_cell_.element = overflow_elem_.get();
			overflow_cell_.cell = template_cell;
		}
		notify_isolated_layout_changed();
	}

	template <invocable_elem_init_func Fn, typename... Args>
	overflow_sequence_create_result<elem_init_func_create_t<Fn>, layout::linear_cell> create_overflow_elem(Fn&& init, Args&&... args){
		elem_ptr eptr{get_scene(), this, std::forward<Fn>(init), std::forward<Args>(args)...};
		set_overflow_elem(std::move(eptr));
		return overflow_sequence_create_result{static_cast<elem_init_func_create_t<Fn>&>(*overflow_elem_), overflow_cell_.cell};
	}

	template <std::invocable<layout::linear_cell&> Fn>
	void modify_overflow_elem_cell(Fn&& fn){
		if constexpr (std::predicate<Fn&&, layout::linear_cell&>){
			if(std::invoke(std::forward<Fn>(fn), overflow_cell_.cell)){
				notify_isolated_layout_changed();
			}
		}else{
			std::invoke(std::forward<Fn>(fn), overflow_cell_.cell);
			notify_isolated_layout_changed();
		}
	}


	[[nodiscard]] bool is_scissor_required() const noexcept {
		return requires_scissor_;
	}

	[[nodiscard]] bool is_overflowed() const noexcept {
		return is_overflowed_;
	}


	[[nodiscard]] elem_span exposed_children() const noexcept final {

		return elem_span{exposed_children_.data(), exposed_children_.size()};
	}

	bool update_abs_src(math::vec2 parent_content_src) noexcept override {
		if (sequence::update_abs_src(parent_content_src)) {
			if (overflow_elem_) {
				overflow_elem_->update_abs_src(content_src_pos_abs());
			}
			return true;
		}
		return false;
	}

	void select_entries(std::span<entry>& entries, math::vec2 available, float gap, bool arrange) override {
		const float limit = available.*layout::get_vec_ptr(get_direction()).main;
		auto required = [&](std::span<entry> line){
			float n{};
			for(std::size_t i=0; i<line.size(); ++i){
				if(i) n += gap + line[i-1].after + line[i].before;
				n += line[i].main.minimum();
			}
			return n;
		};
		const bool overflow = required(entries) > limit;
		if(overflow){
			const auto split = std::min(split_index_,entries.size());
			auto suffix = entries.size();
			float used = required(entries.first(split));
			const bool indicator = overflow_elem_ && !overflow_elem_->is_collapsed() && split < suffix;
			entry more{};
			if(indicator){
				more = measure_item(overflow_cell_,available);
				used += more.main.minimum() + (split ? entries[split-1].after + gap + more.before : 0);
			}
			const bool prefix = split || indicator;
			const float after = indicator ? more.after : split ? entries[split-1].after : 0;
			while(suffix > split + static_cast<std::size_t>(indicator)){
				const auto& c = entries[suffix-1];
				const float next = used + c.main.minimum() + (suffix < entries.size() ?
					c.after + gap + entries[suffix].before : 0);
				if(next + (prefix ? after + gap + c.before : 0) > limit) break;
				used = next;
				--suffix;
			}
			std::size_t out = split;
			if(indicator) entries[out++] = more;
			while(suffix < entries.size()) entries[out++] = entries[suffix++];
			entries = entries.first(out);
		}
		if(!arrange) return;
		is_overflowed_ = overflow;
		requires_scissor_ = required(entries) > limit;
		old_exposed_children_.swap(exposed_children_);
		exposed_children_.clear();
		for(auto& item : entries) exposed_children_.push_back(item.slot->element);
		for(auto* e : old_exposed_children_){
			if(std::ranges::find(exposed_children_,e) == exposed_children_.end()) e->on_display_state_changed(false,false);
		}
		for(auto* e : exposed_children_){
			if(std::ranges::find(old_exposed_children_,e) == old_exposed_children_.end()){
				e->push_action<action::alpha_ctx_fade_in_action>(15.f);
				e->on_display_state_changed(true,false);
			}
		}
		old_exposed_children_.clear();
	}

	void clear() noexcept override {
		sequence::clear();
		exposed_children_.clear();
		notify_isolated_layout_changed();
	}

	element_collect_buffer collect_children() const override{
		element_collect_buffer rst{};
		rst.push_back(children_.as_span());
		if(overflow_elem_)rst.push_back(*overflow_elem_);
		return rst;
	}


protected:
	[[nodiscard]] bool should_clip_overflow() const noexcept override{
		return requires_scissor_ || basic_group::should_clip_overflow();
	}

};
}
