module;

#include <cassert>

export module mo_yanxi.gui.elem.celled_group;

export import mo_yanxi.gui.elem.group;
export import mo_yanxi.gui.infrastructure;
export import mo_yanxi.gui.layout.cell;


import std;

namespace mo_yanxi::gui{

// Resolve the slot by index on each access. Reallocation is harmless, and
// inserts or erases before this element only require a lookup on the next use.
export
template <typename Elem, typename Cell>
struct create_handle {
	Elem* element{};
	void* owner{};
	mutable std::size_t index{};
	Cell& (*lookup)(void*, std::size_t&, const gui::elem*){};

	Elem& elem() const noexcept { return *element; }
	Elem* operator->() const noexcept { return element; }
	explicit operator bool() const noexcept { return element != nullptr; }
	Cell& cell() const { return lookup(owner, index, element); }

	template <std::derived_from<Elem> T>
	create_handle<T, Cell> cast_to() const noexcept {
		return {static_cast<T*>(element), owner, index, lookup};
	}
};

export
template <typename T>
struct cell_adaptor{
	using cell_type = T;
	elem* element{};
	T cell{};
	rect allocated_region{};

	[[nodiscard]] constexpr cell_adaptor() noexcept = default;

	[[nodiscard]] constexpr cell_adaptor(elem* element, const T& cell) noexcept
	: element{element},
	cell{cell}{
	}

	void apply(elem& group) const requires(std::derived_from<T, layout::basic_cell>){
		cell.apply_to(group, *element, allocated_region);
	}

	bool update_relative_src(math::vec2 parent_content_src) const requires(std::derived_from<T, layout::basic_cell>){
		return cell.update_relative_src(*element, allocated_region, parent_content_src);
	}

	bool update_relative_src(math::vec2 parent_content_src, float lerp_alpha) const requires(std::derived_from<T, layout::basic_cell>){
		return cell.update_relative_src(*element, allocated_region, parent_content_src, lerp_alpha);
	}

	const T* operator->() const noexcept{
		return std::addressof(cell);
	}

	T* operator->() noexcept{
		return std::addressof(cell);
	}
};

enum struct children_position_state{
	on_add,
	on_smooth,
	on_smooth_done,
};

export
template <typename CellTy, typename Adaptor = cell_adaptor<CellTy>>
struct universal_group : public basic_group{
	using cell_type = CellTy;
	using adaptor_type = Adaptor;

	cell_type template_cell{};

protected:
	bool has_smooth_pos_animation_{};
	mr::heap_vector<adaptor_type> cells_{get_heap_allocator<adaptor_type>()};

public:
	using basic_group::basic_group;

	bool update(float delta_in_ticks) override{
		if(!basic_group::update(delta_in_ticks))return false;

		if(has_smooth_pos_animation_){
			if(auto done = !update_children_src(delta_in_ticks)){
				this->post_task([](elem& e){util::update_erase(e, update_channel::position);});
			}
		}

		return true;
	}

	[[nodiscard]] std::span<const adaptor_type> cells() const noexcept{
		return cells_;
	}

	void clear() noexcept override{
		cells_.clear();
		basic_group::clear();
	}

	void erase_afterward(std::size_t where) override{
		cells_.erase(cells_.begin() + where);
		basic_group::erase_afterward(where);
	}

	void erase_instantly(std::size_t where) override{
		cells_.erase(cells_.begin() + where);
		basic_group::erase_instantly(where);
	}


	elem& insert(std::size_t where, elem_ptr&& elemPtr) final{
		where = std::min<std::size_t>(where, cells_.size());
		cells_.emplace(cells_.begin() + where, elemPtr.get(), template_cell);
		return basic_group::insert(where, std::move(elemPtr));
	}

	template <typename E = elem>
	create_handle<E, cell_type> insert_and_get(std::size_t where, elem_ptr ptr){
		where = std::min<std::size_t>(where, cells_.size());
		auto& e = insert(where, std::move(ptr));
		return {static_cast<E*>(&e), this, where,
			[](void* owner, std::size_t& i, const elem* target) -> cell_type& {
				auto& cells = static_cast<universal_group*>(owner)->cells_;
				if(i >= cells.size() || cells[i].element != target){
					auto it = std::ranges::find(cells, target, &adaptor_type::element);
					if(it == cells.end()) throw std::out_of_range{"cell removed from group"};
					i = it - cells.begin();
				}
				return cells[i].cell;
			}};
	}

	elem_ptr exchange(std::size_t where, elem_ptr&& elem, bool force_isolated_notify) override{
		auto* p = elem.get();
		auto rst = basic_group::exchange(where, std::move(elem), force_isolated_notify);
		cells_[where].element = p;

		return rst;
	}

	template <std::derived_from<elem> E, std::derived_from<universal_group> G, typename... Args>
		requires (std::constructible_from<E, scene&, elem*, Args...>)
	create_handle<E, cell_type> emplace(this G& self, std::size_t where, Args&&... args){
		elem_ptr eptr{self.get_scene(), &self, std::in_place_type<E>, std::forward<Args>(args)...};
		return self.template insert_and_get<E>(where, std::move(eptr));
	}

	template <invocable_elem_init_func Fn, std::derived_from<universal_group> G, typename... Args>
	create_handle<elem_init_func_create_t<Fn>, cell_type> create(
		this G& self,
		std::size_t where, Fn&& init,
		Args&&... args
	){
		elem_ptr eptr{self.get_scene(), &self, std::forward<Fn>(init), std::forward<Args>(args)...};
		return self.template insert_and_get<elem_init_func_create_t<Fn>>(where, std::move(eptr));
	}

	template <std::derived_from<elem> E, std::derived_from<universal_group> G, typename... Args>
		requires (std::constructible_from<E, scene&, elem*, Args...>)
	create_handle<E, cell_type> emplace_back(this G& self, Args&&... args){
		return self.template emplace<E>(self.children_.size(), std::forward<Args>(args)...);
	}

	template <invocable_elem_init_func Fn, std::derived_from<universal_group> G, typename... Args>
	create_handle<elem_init_func_create_t<Fn>, cell_type> create_back(this G& self, Fn&& init, Args&&... args){
		return self.create(self.children_.size(), std::forward<Fn>(init), std::forward<Args>(args)...);
	}

	cell_type& get_last_cell() noexcept{
		assert(!cells_.empty());
		return cells_.back().cell;
	}

	[[nodiscard]] bool is_pos_smooth() const noexcept{
		return has_smooth_pos_animation_;
	}

	void set_has_smooth_pos_animation(const bool has_smooth_pos_animation){
		if(util::try_modify(has_smooth_pos_animation_, has_smooth_pos_animation)){
			if(!has_smooth_pos_animation){
				invalidate_layout_self();
				update_children_src_instantly();
				this->post_task([](elem& e){util::update_erase(e, update_channel::position);});
			}else{
				this->post_task([](elem& e){util::update_insert(e, update_channel::position);});
			}
		}
	}

protected:
	bool update_children_src(float delta){
		auto speed = .5f * delta;

		bool any_changed = false;
		for (auto && cell : cells_){
			any_changed = cell.update_relative_src(content_src_pos_abs(), speed) || any_changed;
		}

		if(any_changed){
			refresh_overflowed_state_from_children();
		}

		return any_changed;
	}

	bool update_children_src_instantly(){
		bool any_changed = false;

		for (auto && cell : cells_){
			any_changed = cell.update_relative_src(content_src_pos_abs()) || any_changed;
		}

		return any_changed;
	}

	void layout_elem() override{
		if(!has_smooth_pos_animation_){
			update_children_src_instantly();
		}else{
			if(!cells_.empty()){
				this->sync_run([](elem& e){util::update_insert(e, update_channel::position);});
			}
		}
		basic_group::layout_elem();
	}

	void on_resized() override{
		if(has_smooth_pos_animation_){
			this->sync_run([](elem& e){util::update_insert(e, update_channel::position);});
		}
	}
};

export
template <typename AdaptTy>

using celled_group = universal_group<typename AdaptTy::cell_type, AdaptTy>;
}
