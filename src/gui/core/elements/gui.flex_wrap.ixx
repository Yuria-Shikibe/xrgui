export module mo_yanxi.gui.elem.flex_wrap;
export import mo_yanxi.gui.elem.sequence;

namespace mo_yanxi::gui {
export struct flex_wrap : row {
	flex_wrap(scene& s, elem* parent) : row(s, parent) { set_wrap(true); }
};
}
