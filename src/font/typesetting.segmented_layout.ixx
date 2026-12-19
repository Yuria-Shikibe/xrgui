export module mo_yanxi.typesetting.segmented_layout;

import std;
import mo_yanxi.typesetting;
import mo_yanxi.typesetting.rich_text;
import mo_yanxi.math.vector2;

namespace mo_yanxi::typesetting {
export struct text_segment {
    std::uint32_t start_pos{};
    std::uint32_t end_pos{};
    bool is_dirty{true};

    // 局部的排版结果（内部坐标从 0,0 起算）
    glyph_layout local_layout{};

    // 组装后的全局偏移量（例如该段落左上角在整个文档中的坐标）
    math::vec2 global_offset{};

    [[nodiscard]] constexpr std::uint32_t length() const noexcept {
        return end_pos - start_pos;
    }

    [[nodiscard]] text_segment() noexcept = default;

    [[nodiscard]] text_segment(std::uint32_t start_pos, std::uint32_t end_pos) noexcept
	    : start_pos(start_pos),
	    end_pos(end_pos){
    }
};

export class segmented_layout_manager {
private:
    std::vector<text_segment> segments_;
    const tokenized_text* source_text_{nullptr};
    math::vec2 total_extent_{};
    std::optional<layout_config> last_config_;
    bool had_tokens_{};

    static std::uint32_t shift_position(std::uint32_t pos, std::int64_t diff) {
        const std::int64_t shifted = static_cast<std::int64_t>(pos) + diff;
        if (shifted < 0 || shifted > static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max())) {
            throw std::out_of_range{"segmented_layout_manager edit shifts segment outside uint32 range"};
        }
        return static_cast<std::uint32_t>(shifted);
    }

    static void append_line_segments(
        std::u32string_view chars,
        std::uint32_t start,
        std::uint32_t end,
        std::vector<text_segment>& out) {
        if (start > end || end > chars.size()) {
            throw std::out_of_range{"segmented_layout_manager segment range outside source text"};
        }

        if (start == end) {
            if (!chars.empty() &&
                (start == 0 || start == chars.size() || chars[start] == U'\n' || chars[start - 1] == U'\n')) {
                out.emplace_back(start, end);
            }
            return;
        }

        std::uint32_t current_start = start;
        for (std::uint32_t i = start; i < end; ++i) {
            if (chars[i] == U'\n') {
                out.emplace_back(current_start, i);
                current_start = i + 1;
            }
        }

        if (current_start < end || chars[end - 1] == U'\n') {
            out.emplace_back(current_start, end);
        }
    }

public:
    [[nodiscard]] segmented_layout_manager() = default;
    [[nodiscard]] explicit(false) segmented_layout_manager(const tokenized_text& text){
	    bind_text(text);
    }

    void bind_text(const tokenized_text& text) {
    	if(source_text_ == &text)return;
        source_text_ = &text;
        invalidate_all();
    }

    // 1. 增量更新段落：精准剔除受影响的段落并重新划分，保留安全段落的缓存
    void apply_edit(std::uint32_t edit_start, std::uint32_t old_len, std::uint32_t new_len) {
        if (!source_text_) {
            throw std::logic_error{"segmented_layout_manager::apply_edit called before bind_text"};
        }
        if (old_len == 0 && new_len == 0) {
            // A markup-only edit can change styles without changing visible text.
            if (had_tokens_ || !source_text_->get_tokens().empty()) {
                for (auto& seg : segments_) if (seg.end_pos >= edit_start) seg.is_dirty = true;
            }
            return;
        }

        const auto chars = source_text_->get_text();
        const std::uint64_t new_size = chars.size();
        const std::uint64_t old_size = new_size + old_len - new_len;
        const std::uint64_t old_end = static_cast<std::uint64_t>(edit_start) + old_len;
        const std::uint64_t new_end = static_cast<std::uint64_t>(edit_start) + new_len;
        if (new_size > std::numeric_limits<std::uint32_t>::max() ||
            old_size > std::numeric_limits<std::uint32_t>::max() ||
            edit_start > old_size || old_end > old_size || new_end > new_size) {
            throw std::out_of_range{"segmented_layout_manager edit range outside source text"};
        }

        if (segments_.empty()) {
            invalidate_all();
            return;
        }

        const std::int64_t diff = static_cast<std::int64_t>(new_len) - static_cast<std::int64_t>(old_len);

        auto start_it = segments_.end();
        auto end_it = segments_.begin();

        // 寻找受影响的段落区间 [start_it, end_it)
        for (auto it = segments_.begin(); it != segments_.end(); ++it) {
            const bool intersects = static_cast<std::uint64_t>(it->start_pos) <= old_end &&
                static_cast<std::uint64_t>(it->end_pos) >= edit_start;
            if (intersects) {
                if (start_it == segments_.end()) start_it = it;
                end_it = it + 1;
            }
        }

        if (start_it == segments_.end()) {
            throw std::out_of_range{"segmented_layout_manager edit does not touch any cached segment"};
        }

        std::uint32_t affected_old_start = start_it->start_pos;
        std::uint32_t affected_old_end = (end_it - 1)->end_pos;

        // 平移未受影响的后续段落的索引
        for (auto it = end_it; it != segments_.end(); ++it) {
            // A changed opening tag can affect every following paragraph.
            if (had_tokens_ || !source_text_->get_tokens().empty()) it->is_dirty = true;
            it->start_pos = segmented_layout_manager::shift_position(it->start_pos, diff);
            it->end_pos = segmented_layout_manager::shift_position(it->end_pos, diff);
            for (auto& cluster : it->local_layout.clusters) {
                cluster.cluster_index = segmented_layout_manager::shift_position(cluster.cluster_index, diff);
            }
        }

        std::uint32_t affected_new_end = segmented_layout_manager::shift_position(affected_old_end, diff);
        std::vector<text_segment> new_sub_segments;
        segmented_layout_manager::append_line_segments(chars, affected_old_start, affected_new_end, new_sub_segments);

        const std::size_t replace_start = static_cast<std::size_t>(start_it - segments_.begin());
        const std::size_t replace_end = static_cast<std::size_t>(end_it - segments_.begin());
        segments_.erase(segments_.begin() + replace_start, segments_.begin() + replace_end);
        segments_.insert(
            segments_.begin() + replace_start,
            std::make_move_iterator(new_sub_segments.begin()),
            std::make_move_iterator(new_sub_segments.end()));
        if (segments_.empty()) total_extent_ = {};
        else assemble_coordinates();
    }

    // 全量重建所有段落
    void invalidate_all(){
	    segments_.clear();
	    total_extent_ = {};
	    if(!source_text_ || source_text_->empty()) return;
        const auto chars = source_text_->get_text();
        segmented_layout_manager::append_line_segments(
            chars, 0, static_cast<std::uint32_t>(chars.size()), segments_);
    }

    // 2. 核心更新逻辑：只排版脏段落
    void update_layouts(layout_context& ctx, const layout_config& config = {}) {
        if (!source_text_) return;

        // optional_vec2 uses NaNs for unset values. Cache the effective values,
        // including the current screen PPI, so unchanged defaults compare equal.
        auto effective = config;
        effective.screen_ppi = config.get_screen_ppi();
        effective.default_font_size = config.get_default_font_size();
        if (!last_config_ || *last_config_ != effective) {
            for (auto& seg : segments_) seg.is_dirty = true;
            last_config_ = std::move(effective);
        }
        had_tokens_ = !source_text_->get_tokens().empty();
        bool layout_changed = false;

        for (auto& seg : segments_) {
            if (!seg.is_dirty) continue;

            auto length = seg.length();
            const auto text = source_text_->get_text();
            // The segment range includes CR but excludes its LF separator.
            if (length && seg.end_pos < text.size() && text[seg.end_pos-1] == U'\r' &&
                text[seg.end_pos] == U'\n') --length;
            tokenized_text_view view{*source_text_, seg.start_pos, length};
            ctx.layout(view, config, seg.local_layout);

            // 重要：HarfBuzz 产生的 cluster_index 是基于局部视图的 (从 0 开始)，
            // 我们必须将其补偿回全局坐标，以确保外层命中测试和游标逻辑的正确性。
            for (auto& cluster : seg.local_layout.clusters) {
                cluster.cluster_index += seg.start_pos;
            }

            seg.is_dirty = false;
            layout_changed = true;
        }

        if (layout_changed) {
            assemble_coordinates();
        }
    }

    [[nodiscard]] const std::vector<text_segment>& get_segments() const noexcept {
        return segments_;
    }

    [[nodiscard]] math::vec2 get_extent() const noexcept {
        return total_extent_;
    }

	template <typename S>
	auto begin(this S&& self) noexcept{
	    return std::forward_like<S>(self.segments_).begin();
    }

	template <typename S>
	auto end(this S&& self) noexcept{
	    return std::forward_like<S>(self.segments_).end();
    }

    // 4. 全局命中测试代理
    [[nodiscard]] glyph_layout::hit_result hit_test(math::vec2 pos, line_alignment align) const noexcept {
        if (segments_.empty()) return {};

        const text_segment* target_seg = &segments_.front();
        bool is_vertical = false;

        // 根据排版方向寻找命中的段落
        for (const auto& seg : segments_) {
            const auto dir = seg.local_layout.direction;
            is_vertical = (dir == layout_direction::ttb || dir == layout_direction::btt);

            if (is_vertical) {
                // 垂直文本，段落沿 X 轴堆叠
                if (pos.x < seg.global_offset.x + seg.local_layout.extent.x) {
                    target_seg = &seg;
                    break;
                }
            } else {
                // 水平文本，段落沿 Y 轴堆叠
                if (pos.y < seg.global_offset.y + seg.local_layout.extent.y) {
                    target_seg = &seg;
                    break;
                }
            }
            // 如果没 break，target_seg 会保留最后一个段落（作为越界兜底）
            target_seg = &seg;
        }

        // 将全局坐标转换为目标段落的局部坐标进行精确碰撞
        math::vec2 local_pos = pos - target_seg->global_offset;
        return target_seg->local_layout.hit_test(local_pos, align);
    }

private:
    // 3. 线性组装：计算每个段落的全局坐标
    void assemble_coordinates() {
        total_extent_ = {0.f, 0.f};
        math::vec2 current_offset{0.f, 0.f};

        for (auto& seg : segments_) {
            seg.global_offset = current_offset;
            const auto& ext = seg.local_layout.extent;

            // 根据局部排版方向动态堆叠段落
            if (seg.local_layout.direction == layout_direction::ttb || seg.local_layout.direction == layout_direction::btt) {
                // 垂直排版：段落横向铺开
                total_extent_.y = std::max(total_extent_.y, ext.y);
                current_offset.x += ext.x;
            } else {
                // 水平排版：段落纵向铺开
                total_extent_.x = std::max(total_extent_.x, ext.x);
                current_offset.y += ext.y;
            }
        }

        // 结算最终高度或宽度
        if (!segments_.empty()) {
            const auto last_dir = segments_.back().local_layout.direction;
            if (last_dir == layout_direction::ttb || last_dir == layout_direction::btt) {
                total_extent_.x = current_offset.x;
            } else {
                total_extent_.y = current_offset.y;
            }
        }
    }
};

}
