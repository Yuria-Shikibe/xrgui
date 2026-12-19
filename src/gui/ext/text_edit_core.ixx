module;

#include <cassert>

export module mo_yanxi.gui.text_edit_core;

import std;
import mo_yanxi.typesetting;
import mo_yanxi.history_stack;
import mo_yanxi.math.vector2;

namespace mo_yanxi::gui{


export
struct caret_section{
	unsigned src;
	unsigned dst;

	[[nodiscard]] constexpr auto length() const noexcept{
		return src > dst ? src - dst : dst - src;
	}

	[[nodiscard]] constexpr bool has_region() const noexcept{
		return src != dst;
	}

	[[nodiscard]] constexpr caret_section get_ordered() const noexcept{
		auto [min_val, max_val] = std::minmax(src, dst);
		return {min_val, max_val};
	}

	constexpr bool operator==(const caret_section&) const noexcept = default;
};

enum class char_class { whitespace, word, punctuation, other };

enum class text_edit_type{
	insert, del, replace
};

struct text_edit_delta{
	text_edit_type type{};
	caret_section caret_state{};
	std::size_t position{};
	std::u32string text_before{};
	std::u32string text_after{};
};

class edit_history{
private:
	mo_yanxi::procedure_history_stack<text_edit_delta, std::deque<text_edit_delta>> history_{};

public:
	edit_history() = default;

	inline explicit edit_history(const std::size_t capacity) : history_(capacity){
	}

	inline void commit_insertion(const std::u32string_view content, const caret_section caret, const std::size_t where,
		const std::u32string_view text){
		history_.push(text_edit_delta{
				.type = text_edit_type::insert,
				.caret_state = caret,
				.position = where,
				.text_after = std::u32string{text}
			});
	}

	inline void commit_delete(const std::u32string_view content, const caret_section caret, const std::size_t where,
		const std::size_t length){
		history_.push(text_edit_delta{
				.type = text_edit_type::del,
				.caret_state = caret,
				.position = where,
				.text_before = std::u32string{content.substr(where, length)}
			});
	}

	inline void commit_replace(const std::u32string_view content, const caret_section caret, const std::size_t where,
		const std::size_t length, const std::u32string_view inserted){
		history_.push(text_edit_delta{
				.type = text_edit_type::replace,
				.caret_state = caret,
				.position = where,
				.text_before = std::u32string{content.substr(where, length)},
				.text_after = std::u32string{inserted}
			});
	}

	inline bool undo(std::u32string& target, caret_section& caret){
		if(auto* op = history_.to_prev()){
			switch(op->type){
			case text_edit_type::insert : target.erase(op->position, op->text_after.size());
				break;
			case text_edit_type::del : target.insert(op->position, op->text_before);
				break;
			case text_edit_type::replace : target.replace(op->position, op->text_after.size(), op->text_before);
				break;
			}
			caret = op->caret_state;
			return true;
		}
		return false;
	}

	inline bool redo(std::u32string& target, caret_section& caret){
		if(auto* op = history_.to_next()){
			switch(op->type){
			case text_edit_type::insert : target.insert(op->position, op->text_after);
				caret = caret_section(op->caret_state.src + (unsigned)op->text_after.size(), op->caret_state.dst + (unsigned)op->text_after.size());
				break;
			case text_edit_type::del : target.erase(op->position, op->text_before.size());
				caret = op->caret_state;
				break;
			case text_edit_type::replace : target.replace(op->position, op->text_before.size(), op->text_after);
				caret = op->caret_state;
				break;
			}
			return true;
		}
		return false;
	}

	inline void clear_redo() noexcept {
		history_.truncate();
	}
};

export class text_editor_core{
private:
	caret_section caret_{};
	edit_history history_{64};

	std::optional<float> preferred_cross_pos_{};

	[[nodiscard]] static constexpr unsigned text_index(const std::size_t index) noexcept{
		return (unsigned)index;
	}

	static constexpr bool cares_about(const char32_t code) noexcept{
		if(code > 127) return true;
		return std::isalnum(code) || code == U'_';
	}

	inline void merge_caret(unsigned index, bool select, unsigned max_size) noexcept{
		caret_.dst = std::clamp(index, unsigned{0}, max_size);
		if(!select){
			caret_.src = caret_.dst;
		}
	}

	inline void reset_preferred_cross_pos() noexcept{
		preferred_cross_pos_ = std::nullopt;
	}

	struct line_bounds{
		unsigned start_idx;
		unsigned end_idx;
		unsigned visual_end;
	};

	[[nodiscard]] inline line_bounds get_line_bounds(const typesetting::glyph_layout& layout, const std::u32string_view text_buffer_, unsigned line_idx) const {
        if (std::cmp_greater_equal(line_idx, layout.lines.size())) {
            return {0, 0, 0};
        }

        const auto& line = layout.lines[line_idx];

        if (line.cluster_range.size == 0) {
            unsigned idx = 0;
            if (line.cluster_range.pos > 0 && line.cluster_range.pos <= layout.clusters.size()) {
                const auto& prev = layout.clusters[line.cluster_range.pos - 1];
                idx = prev.cluster_index + prev.cluster_span;
            } else if (!text_buffer_.empty()) {
                idx = text_index(text_buffer_.size());
            }
            return {idx, idx, idx};
        }

        const auto& first_c = layout.clusters[line.cluster_range.pos];
        const auto& last_c = layout.clusters[line.cluster_range.pos + line.cluster_range.size - 1];

        unsigned start = first_c.cluster_index;
        unsigned end = last_c.cluster_index + last_c.cluster_span;
        unsigned visual_end = end;

        if (visual_end > start && visual_end <= text_buffer_.size()) {
            char32_t last_char = text_buffer_[visual_end - 1];
            if (last_char == U'\n' || last_char == U'\r') {
                visual_end--;
                if (visual_end > start && text_buffer_[visual_end - 1] == U'\r') {
                    visual_end--;
                }
            }
        }
        return {start, end, visual_end};
    }

    [[nodiscard]] inline unsigned get_line_index(const typesetting::glyph_layout& layout, const std::u32string_view text_buffer_, unsigned pos) const {
        if (layout.lines.empty()) return 0;

        for (unsigned i = 0; std::cmp_less(i, layout.lines.size()); ++i) {
            auto b = get_line_bounds(layout, text_buffer_, i);
            if (pos >= b.start_idx && pos < b.end_idx) return i;
            if (i == text_index(layout.lines.size() - 1) && pos == b.end_idx) return i;
        }
        return layout.lines.size() > 0 ? text_index(layout.lines.size() - 1) : 0;
    }

public:
	text_editor_core() = default;

	[[nodiscard]] inline caret_section get_caret() const noexcept{ return caret_; }

	inline void reset_state(){
		caret_ = {0, 0};
		history_ = edit_history{64};
		reset_preferred_cross_pos();
	}



	inline bool insert_text(std::u32string& text_buffer_, std::u32string_view inserted_text){
		if(inserted_text.empty()) return false;
		reset_preferred_cross_pos();

		if(caret_.has_region()){
			auto sorted = caret_.get_ordered();
			history_.commit_replace(text_buffer_, caret_, sorted.src, sorted.length(), inserted_text);
			text_buffer_.replace(sorted.src, sorted.length(), inserted_text);
			caret_.dst = sorted.src + text_index(inserted_text.size());
		} else{
			history_.commit_insertion(text_buffer_, caret_, caret_.dst, inserted_text);
			text_buffer_.insert(caret_.dst, inserted_text);
			caret_.dst += text_index(inserted_text.size());
		}
		caret_.src = caret_.dst;
		return true;
	}

	inline bool delete_selection(std::u32string& text_buffer_){
		if(!caret_.has_region()) return false;
		reset_preferred_cross_pos();
		auto sorted = caret_.get_ordered();
		history_.commit_delete(text_buffer_, caret_, sorted.src, sorted.length());
		text_buffer_.erase(sorted.src, sorted.length());
		caret_ = {sorted.src, sorted.src};
		return true;
	}

	static unsigned boundary(std::u32string_view text, unsigned index, bool forward){
		while(!typesetting::is_edit_boundary(text, index)){
			if(forward) ++index;
			else --index;
		}
		return index;
	}

	inline bool action_backspace(std::u32string& text_buffer_){
		if(delete_selection(text_buffer_)) return true;
		if(caret_.dst == 0) return false;
		reset_preferred_cross_pos();

		const auto prev = boundary(text_buffer_, caret_.dst-1, false);
		history_.commit_delete(text_buffer_, caret_, prev, caret_.dst-prev);
		text_buffer_.erase(prev, caret_.dst-prev);
		caret_.dst = prev;
		caret_.src = caret_.dst;
		return true;
	}

	inline bool action_delete(std::u32string& text_buffer_){
		if(delete_selection(text_buffer_)) return true;
		if(std::cmp_greater_equal(caret_.dst, text_buffer_.size())) return false;
		reset_preferred_cross_pos();

		const auto length = boundary(text_buffer_, caret_.dst+1, true) - caret_.dst;
		history_.commit_delete(text_buffer_, caret_, caret_.dst, length);
		text_buffer_.erase(caret_.dst, length);
		return true;
	}

	inline bool undo(std::u32string& text_buffer_){
		reset_preferred_cross_pos();
		return history_.undo(text_buffer_, caret_);
	}

	inline bool redo(std::u32string& text_buffer_){
		reset_preferred_cross_pos();
		return history_.redo(text_buffer_, caret_);
	}

	inline void clear_redo() noexcept {
		history_.clear_redo();
	}
	

	inline void action_move_left(const std::u32string_view text_buffer_, bool select){
		reset_preferred_cross_pos();
		if(!select && caret_.has_region()){
			merge_caret(caret_.get_ordered().src, false, text_index(text_buffer_.size()));
			return;
		}
		if(caret_.dst > 0) merge_caret(boundary(text_buffer_, caret_.dst-1, false), select, text_index(text_buffer_.size()));
	}

	inline void action_move_right(const std::u32string_view text_buffer_, bool select){
		reset_preferred_cross_pos();
		if(!select && caret_.has_region()){
			merge_caret(caret_.get_ordered().dst, false, text_index(text_buffer_.size()));
			return;
		}
		if(std::cmp_less(caret_.dst, text_buffer_.size())) merge_caret(boundary(text_buffer_, caret_.dst+1, true), select, text_index(text_buffer_.size()));
	}

	static constexpr char_class get_char_class(const char32_t code) noexcept {
		if (code == U' ' || code == U'\t' || code == U'\n' || code == U'\r') return char_class::whitespace;
		if (code < 128) {
			if (std::isalnum(code) || code == U'_') return char_class::word;
			return char_class::punctuation;
		}
		
		
		return char_class::other;
	}

	inline void action_jump_left(const typesetting::glyph_layout& layout, const std::u32string_view text_buffer_, bool select) {
		reset_preferred_cross_pos();
		if (!select && caret_.has_region()) {
			merge_caret(caret_.get_ordered().src, false, text_index(text_buffer_.size()));
			return;
		}
		if (caret_.dst == 0) return;

		unsigned p = caret_.dst;

		
		while (p > 0 && get_char_class(text_buffer_[p - 1]) == char_class::whitespace) {
			p--;
		}

		
		if (p > 0) {
			char_class target_class = get_char_class(text_buffer_[p - 1]);
			while (p > 0 && get_char_class(text_buffer_[p - 1]) == target_class) {
				p--;
			}
		}

		merge_caret(boundary(text_buffer_, p, false), select, text_index(text_buffer_.size()));
	}

	inline void action_jump_right(const typesetting::glyph_layout& layout, const std::u32string_view text_buffer_, bool select) {
		reset_preferred_cross_pos();
		if (!select && caret_.has_region()) {
			merge_caret(caret_.get_ordered().dst, false, text_index(text_buffer_.size()));
			return;
		}
		if (std::cmp_greater_equal(caret_.dst, text_buffer_.size())) return;

		unsigned p = caret_.dst;

		
		
		char_class target_class = get_char_class(text_buffer_[p]);
		while (std::cmp_less(p, text_buffer_.size()) && get_char_class(text_buffer_[p]) == target_class) {
			p++;
		}

		
		
		if (target_class != char_class::whitespace) {
			while (std::cmp_less(p, text_buffer_.size()) && get_char_class(text_buffer_[p]) == char_class::whitespace) {
				p++;
			}
		}

		merge_caret(boundary(text_buffer_, p, true), select, text_index(text_buffer_.size()));
	}

	inline void action_move_line_begin(const typesetting::glyph_layout& layout, const std::u32string_view text_buffer_, bool select){
		reset_preferred_cross_pos();
		if(layout.empty()){
			merge_caret(0, select, text_index(text_buffer_.size()));
			return;
		}
		unsigned line_idx = get_line_index(layout, text_buffer_, caret_.dst);
		auto bounds = get_line_bounds(layout, text_buffer_, line_idx);
		merge_caret(bounds.start_idx, select, text_index(text_buffer_.size()));
	}

	inline void action_move_line_end(const typesetting::glyph_layout& layout, const std::u32string_view text_buffer_, bool select){
		reset_preferred_cross_pos();
		if(layout.empty()){
			merge_caret(text_index(text_buffer_.size()), select, text_index(text_buffer_.size()));
			return;
		}
		unsigned line_idx = get_line_index(layout, text_buffer_, caret_.dst);
		auto bounds = get_line_bounds(layout, text_buffer_, line_idx);
		merge_caret(bounds.visual_end, select, text_index(text_buffer_.size()));
	}

	
	inline void action_select_all(const std::u32string_view text_buffer_) noexcept {
		reset_preferred_cross_pos();
		caret_.src = 0;
		caret_.dst = text_index(text_buffer_.size());
	}

	inline bool action_hit_test(const typesetting::glyph_layout& layout, const std::u32string_view text_buffer_, math::vec2 pos, typesetting::line_alignment align,
		bool select){
		reset_preferred_cross_pos();
		if(layout.empty()){
			merge_caret(0, select, text_index(text_buffer_.size()));
			return false;
		}

		auto hit = layout.hit_test(pos, align);
		
		if(hit && hit.source){
			unsigned new_index = hit.source->cluster_index + hit.span_offset;
			unsigned line_idx = static_cast<unsigned>(hit.source_line - layout.lines.data());
			auto bounds = get_line_bounds(layout, text_buffer_, line_idx);
			new_index = std::clamp(new_index, bounds.start_idx, bounds.visual_end);

			merge_caret(boundary(text_buffer_, new_index, hit.span_offset * 2 >= hit.source->cluster_span), select, text_index(text_buffer_.size()));
			return true;
		}

		
		
		const bool is_vertical_layout = (layout.direction == typesetting::layout_direction::ttb || layout.direction == typesetting::layout_direction::btt);
		unsigned closest_line_idx = 0;
		float min_dist = std::numeric_limits<float>::max();

		for (unsigned i = 0; std::cmp_less(i, layout.lines.size()); ++i) {
			auto align_res = layout.lines[i].calculate_alignment(layout.extent, align, layout.direction);
			float dist = is_vertical_layout ? std::abs(align_res.start_pos.x - pos.x) : std::abs(align_res.start_pos.y - pos.y);
			if (dist < min_dist) {
				min_dist = dist;
				closest_line_idx = i;
			}
		}

		
		auto bounds = get_line_bounds(layout, text_buffer_, closest_line_idx);
		merge_caret(bounds.visual_end, select, text_index(text_buffer_.size()));

		
		return true;
	}

	

	inline void move_vertical(const typesetting::glyph_layout& layout, const std::u32string_view text_buffer_, bool move_down, typesetting::line_alignment align, bool select) {
        if (layout.empty() || layout.lines.empty()) return;
        unsigned line_idx = get_line_index(layout, text_buffer_, caret_.dst);

        if (std::cmp_greater_equal(line_idx, layout.lines.size())) {
            line_idx = text_index(layout.lines.size() - 1);
        }

        const bool is_vertical_layout = (layout.direction == typesetting::layout_direction::ttb || layout.direction == typesetting::layout_direction::btt);

        if (!preferred_cross_pos_) {
            const auto& current_line = layout.lines[line_idx];
            const typesetting::logical_cluster* current_cluster = nullptr;

            for (unsigned j = 0; j < current_line.cluster_range.size; ++j) {
                const auto& c = layout.clusters[current_line.cluster_range.pos + j];
                if (caret_.dst >= c.cluster_index && caret_.dst < c.cluster_index + c.cluster_span) {
                    current_cluster = &c;
                    break;
                }
            }
            if (!current_cluster && current_line.cluster_range.size > 0) {
                current_cluster = &layout.clusters[current_line.cluster_range.pos + current_line.cluster_range.size - 1];
            }

            const auto aligned = current_line.calculate_alignment(layout.extent, align, layout.direction);
            preferred_cross_pos_ = current_cluster
                ? aligned.caret_position(*current_cluster, caret_.dst, layout.direction)
                : (is_vertical_layout ? aligned.start_pos.y : aligned.start_pos.x);
        }

        if (move_down && std::cmp_greater_equal(line_idx + 1U, layout.lines.size())) {
            merge_caret(text_index(text_buffer_.size()), select, text_index(text_buffer_.size()));
            return;
        }
        if (!move_down && line_idx == 0) {
            merge_caret(0, select, text_index(text_buffer_.size()));
            return;
        }

        unsigned target_line_idx = move_down ? line_idx + 1 : line_idx - 1;

        if(std::cmp_greater_equal(target_line_idx, layout.lines.size())) {
            merge_caret(text_index(text_buffer_.size()), select, text_index(text_buffer_.size()));
            return;
        }

        const auto& target_line = layout.lines[target_line_idx];
        math::vec2 target_pos{};
        auto target_align_offset = target_line.calculate_alignment(layout.extent, align, layout.direction);

        if (is_vertical_layout) {
            target_pos.y = *preferred_cross_pos_;
            target_pos.x = target_align_offset.start_pos.x + (target_line.rect.descender - target_line.rect.ascender) / 2.0f;
        } else {
            target_pos.x = *preferred_cross_pos_;
            target_pos.y = target_align_offset.start_pos.y + (target_line.rect.descender - target_line.rect.ascender) / 2.0f;
        }

		auto hit = layout.hit_test(target_pos, align);
        if (hit) {
			unsigned new_index = hit.source->cluster_index + hit.span_offset;
			auto bounds = get_line_bounds(layout, text_buffer_, target_line_idx);
			new_index = std::clamp(new_index, bounds.start_idx, bounds.visual_end);
			merge_caret(boundary(text_buffer_, new_index, hit.span_offset * 2 >= hit.source->cluster_span), select, text_index(text_buffer_.size()));
		} else {
			auto bounds = get_line_bounds(layout, text_buffer_, target_line_idx);
			merge_caret(bounds.visual_end, select, text_index(text_buffer_.size()));
		}
    }

	inline void action_move_up(const typesetting::glyph_layout& layout, const std::u32string_view text_buffer_, typesetting::line_alignment align, bool select){
		move_vertical(layout, text_buffer_, false, align, select);
	}

	inline void action_move_down(const typesetting::glyph_layout& layout, const std::u32string_view text_buffer_, typesetting::line_alignment align, bool select){
		move_vertical(layout, text_buffer_, true, align, select);
	}
};
} 
