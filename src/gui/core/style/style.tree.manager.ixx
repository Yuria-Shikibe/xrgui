export module mo_yanxi.gui.style.tree.manager;

import std;
import mo_yanxi.heterogeneous;
import mo_yanxi.type_register;
import mo_yanxi.gui.alloc;
export import mo_yanxi.gui.style.tree;
export import mo_yanxi.gui.style.variant;

namespace mo_yanxi::gui::style {

namespace detail {

template <typename T>
struct is_target_known_node_ptr : std::false_type {};

template <typename T>
struct is_target_known_node_ptr<target_known_node_ptr<T>> : std::true_type {};

template <typename T>
inline constexpr bool is_target_known_node_ptr_v = is_target_known_node_ptr<std::remove_cvref_t<T>>::value;

template <typename T>
concept style_tree_node_composition = requires {
	typename node_trait<std::remove_cvref_t<T>>::target_type;
} && !std::is_void_v<typename node_trait<std::remove_cvref_t<T>>::target_type>
	&& !is_target_known_node_ptr_v<T>;

template<class V> constexpr std::size_t variant_index(V v) noexcept {
	if constexpr(std::is_enum_v<V>) return static_cast<std::size_t>(std::to_underlying(v));
	else return static_cast<std::size_t>(v);
}

// Only live bindings allocate a family revision. The token survives rehash,
// replacement, erase and later registration of the same name.
struct family_revision : referenced_object {
	std::uint64_t version{};
	bool unused() const noexcept { return ref_count() == 1; }
};

struct changes {
	std::uint64_t version{};
	std::unordered_map<type_identity_index, string_hash_map<referenced_ptr<family_revision>>> watched;

	template<class T> referenced_ptr<family_revision> subscribe(std::string_view key) {
		auto& families = watched[unstable_type_identity_of<T>()];
		auto& signal = families[std::string{key}];
		if(!signal) signal = new family_revision{};
		return signal;
	}
	static void publish(auto& families, std::string_view key, std::uint64_t version) noexcept {
		// A default replacement may affect every unresolved name.
		if(!key.empty()) {
			if(auto it = families.find(key); it != families.end()) it->second->version = version;
			return;
		}
		for(auto it = families.begin(); it != families.end();) {
			if(it->second->unused()) it = families.erase(it);
			else (it++)->second->version = version;
		}
	}
	template<class T> void notify(std::string_view key = {}) noexcept {
		++version;
		if(auto it = watched.find(unstable_type_identity_of<T>()); it != watched.end())
			publish(it->second, key, version);
	}
	void notify_all() noexcept {
		++version;
		for(auto& [type, families] : watched) publish(families, {}, version);
	}
};

struct collection_base {
	virtual ~collection_base() = default;
};

}

export template<class Target> class style_family {
	using handle = style_handle<Target>;
	std::vector<handle> variants;
public:
	style_family() = default;
	explicit style_family(handle value) { set(0, std::move(value)); }

	[[nodiscard]] handle find(std::size_t index) const noexcept {
		return index < variants.size() ? variants[index] : handle{};
	}
	[[nodiscard]] handle get(std::size_t index) const noexcept {
		if(auto h = find(index)) return h;
		return find(0);
	}
	template<class V> void set(V variant, handle value) {
		const auto index = detail::variant_index(variant);
		if(index == 0 && !value) throw std::invalid_argument{"A style family needs a default"};
		if(index >= variants.max_size()) throw std::out_of_range{"Invalid style variant"};
		if(index >= variants.size()) variants.resize(index + 1);
		variants[index] = std::move(value);
	}
	[[nodiscard]] bool empty() const noexcept { return variants.empty(); }
	[[nodiscard]] std::size_t size() const noexcept { return variants.size(); }
};

template<class T> struct collection final : detail::collection_base {
	style_family<T> defaults;
	string_hash_map<style_family<T>> named;
	explicit collection(style_handle<T> h) : defaults(std::move(h)) {}
};

export using style_revision = referenced_ptr<detail::family_revision>;
export struct style_tree_manager;
export template<class T> class style_tree_slice {
	friend struct style_tree_manager;
	using handle = style_handle<T>;
	collection<T>* data;
	detail::changes* revision;

	style_tree_slice(collection<T>& c, detail::changes& version) : data(&c), revision(&version) {}

	// The key and index are owned by each proxy. In particular, no pointer
	// to the temporary returned by the preceding operator[] is retained.
	struct proxy {
		collection<T>* data;
		detail::changes* revision;
		std::string key;
		std::size_t index{};
		template<class V> proxy operator[](V v) const { return {data, revision, key, detail::variant_index(v)}; }
		operator handle() const {
			auto it = data->named.find(key);
			return it == data->named.end() ? handle{} : it->second.get(index);
		}
		void operator=(handle h) {
			auto it = data->named.find(key);
			if(it != data->named.end()) it->second.set(index, std::move(h));
			else if(index == 0) data->named.emplace(key, style_family<T>{std::move(h)});
			else throw std::invalid_argument{"Set the default variant first"};
			revision->notify<T>(key);
		}
		void operator=(const proxy& other) { *this = static_cast<handle>(other); }
		template<detail::style_tree_node_composition N> requires std::same_as<node_target_t<N>, T>
		void operator=(N&& n) { *this = make_style(std::forward<N>(n)); }
		void operator=(style_family<T> family) {
			if(index || !family.find(0)) throw std::invalid_argument{"Missing default style"};
			data->named.insert_or_assign(key, std::move(family));
			revision->notify<T>(key);
		}
	};
public:
	[[nodiscard]] proxy operator[](std::string_view key) const { return {data, revision, std::string{key}}; }
	template<class V = std::size_t> [[nodiscard]] handle default_style(V v = {}) const noexcept {
		return data->defaults.get(detail::variant_index(v));
	}
	template<class V = std::size_t> [[nodiscard]] handle find(std::string_view key, V v = {}) const noexcept {
		if(key.empty()) return data->defaults.find(detail::variant_index(v));
		auto it = data->named.find(key);
		return it == data->named.end() ? handle{} : it->second.find(detail::variant_index(v));
	}
	template<class V = std::size_t> [[nodiscard]] handle get_or_default(std::string_view key, V v = {}) const noexcept {
		if(!key.empty()) {
			auto it = data->named.find(key);
			if(it != data->named.end()) if(auto h = it->second.get(detail::variant_index(v))) return h;
		}
		return default_style(v);
	}
	template<class V = std::size_t> [[nodiscard]] handle at(std::string_view key, V v = {}) const {
		return data->named.at(std::string{key}).get(detail::variant_index(v));
	}
	template<class V> void set_default(V v, handle value) const {
		data->defaults.set(v, std::move(value));
		revision->notify<T>();
	}
	void set_default(handle value) const { set_default(0, std::move(value)); }
	template<detail::style_tree_node_composition N> requires std::same_as<node_target_t<N>, T>
	void set_default(N&& n) const { set_default(make_style(std::forward<N>(n))); }
	template<class N> void insert_or_assign(std::string_view key, N&& n) const {
		(*this)[key] = std::forward<N>(n);
	}
	[[nodiscard]] bool contains(std::string_view key) const noexcept { return data->named.contains(key); }
	bool erase(std::string_view key) const {
		if(!data->named.erase(key)) return false;
		revision->notify<T>(key);
		return true;
	}
	[[nodiscard]] bool empty() const noexcept { return data->named.empty(); }
	[[nodiscard]] std::size_t size() const noexcept { return data->named.size(); }
};

export template<class T> using style_slice = style_tree_slice<T>;
export template<class T> auto make_style_tree_family(style_handle<T> h) { return style_family<T>{std::move(h)}; }
export template<detail::style_tree_node_composition N>
auto make_style_tree_family(N&& n) { return make_style_tree_family(make_style(std::forward<N>(n))); }

using style_tree_manager_map_allocator = mr::unvs_allocator<std::pair<const type_identity_index, std::unique_ptr<detail::collection_base>>>;

export struct style_tree_manager {
private:
	std::unordered_map<type_identity_index, std::unique_ptr<detail::collection_base>, std::hash<type_identity_index>,
	                   std::equal_to<>, style_tree_manager_map_allocator> collections;
	detail::changes changes_;

public:
	explicit style_tree_manager(const style_tree_manager_map_allocator& alloc = {}) : collections(alloc) {}
	void reserve(std::size_t count) { collections.reserve(count); }
	[[nodiscard]] std::uint64_t revision() const noexcept { return changes_.version; }
	template<class T> [[nodiscard]] auto watch(std::string_view key) { return changes_.subscribe<T>(key); }

	template<class T> style_slice<T> register_style(style_handle<T> h) {
		if(!h) throw std::invalid_argument{"Missing default style"};
		auto& slot = collections[unstable_type_identity_of<T>()];
		if(!slot) slot = std::make_unique<collection<T>>(std::move(h));
		else *static_cast<collection<T>*>(slot.get()) = collection<T>{std::move(h)};
		changes_.notify<T>();
		return {*static_cast<collection<T>*>(slot.get()), changes_};
	}
	template<detail::style_tree_node_composition N> auto register_style(N&& n) {
		return register_style(make_style(std::forward<N>(n)));
	}
	template<class T> [[nodiscard]] std::optional<style_slice<T>> get_slice() noexcept {
		auto it = collections.find(unstable_type_identity_of<T>());
		if(it == collections.end() || !it->second) return {};
		return style_slice<T>{*static_cast<collection<T>*>(it->second.get()), changes_};
	}
	template<class T, class V = std::size_t> [[nodiscard]] style_handle<T> find(std::string_view key, V v = {}) noexcept {
		auto slice = get_slice<T>();
		return slice ? slice->find(key, v) : style_handle<T>{};
	}
	template<class T, class V = std::size_t> [[nodiscard]] style_handle<T> resolve(std::string_view key, V v = {}) noexcept {
		auto slice = get_slice<T>();
		return slice ? slice->get_or_default(key, v) : style_handle<T>{};
	}
	template<class T, class V = std::size_t> [[nodiscard]] style_handle<T> require(std::string_view key, V v = {}) {
		if(auto h = find<T>(key, v)) return h;
		throw std::out_of_range{std::format("Missing style {} / '{}' [{}]", typeid(T).name(), key, detail::variant_index(v))};
	}
	template<class T, class V = std::size_t> [[nodiscard]] style_handle<T> get_default(V v = {}) noexcept {
		return resolve<T>({}, v);
	}
	template<class T> [[nodiscard]] bool contains() const noexcept { return collections.contains(unstable_type_identity_of<T>()); }
	template<class T> bool erase() noexcept {
		if(!collections.erase(unstable_type_identity_of<T>())) return false;
		changes_.notify<T>();
		return true;
	}
	void clear() noexcept { collections.clear(); changes_.notify_all(); }
	[[nodiscard]] bool empty() const noexcept { return collections.empty(); }
	[[nodiscard]] std::size_t size() const noexcept { return collections.size(); }
};

}
