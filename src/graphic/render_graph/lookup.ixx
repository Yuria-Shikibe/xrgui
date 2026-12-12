export module mo_yanxi.graphic.render_graph.lookup;

export import mo_yanxi.graphic.render_graph;
import mo_yanxi.heterogeneous;

export namespace mo_yanxi::graphic::render_graph {

// Optional, caller-owned names for exact resource versions. Keys own their strings;
// lookup accepts string_view and string literals without allocating a string.
// Erasing a name does not remove a graph resource, and removing a resource does
// not erase its aliases. A removed reference is rejected by the graph on use.
using image_lookup = mo_yanxi::string_hash_map<image_ref>;

template<class T>
using buffer_lookup = mo_yanxi::string_hash_map<buffer_ref<T>>;

}
