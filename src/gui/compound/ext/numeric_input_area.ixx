export module mo_yanxi.gui.compound.numeric_input_area;

import std;
import mo_yanxi.gui.infrastructure;
import mo_yanxi.gui.elem.text_edit;
import mo_yanxi.gui.elem.sequence;
import mo_yanxi.gui.elem.label;
import mo_yanxi.gui.elem.flipper;
import mo_yanxi.gui.elem.arrow_elem;
import mo_yanxi.math;
import mo_yanxi.react_flow;

export namespace mo_yanxi::gui::cpd {
struct numeric_unit {
    double scale{1};
    std::string suffix{};
    double (*to_display)(double){};
    double (*to_storage)(double){};

    static numeric_unit degrees() { return {180.0 / std::numbers::pi, "\u00b0"}; }
    static numeric_unit percent() { return {100, "%"}; }
    double display(double v) const { return to_display ? to_display(v) : v * scale; }
    double storage(double v) const { return to_storage ? to_storage(v) : v / scale; }
};

// Bounds and choices use storage units. Step, snap and precision use display units.
template<class T>
struct numeric_options {
    static_assert(std::is_arithmetic_v<T> && !std::same_as<T, bool>);
    T minimum{std::numeric_limits<T>::lowest()}, maximum{std::numeric_limits<T>::max()};
    double step{1}, pixels_per_step{8}, snap{};
    int precision{-1};
    bool text_input{true}, buttons{}, wrap{}, live{true};
    numeric_unit unit{};
    std::span<const T> choices{};
    bool trim_zeros{};
    std::function<std::string(double)> formatter{};

    void validate() const {
        if (!(minimum <= maximum && std::isfinite(minimum) && std::isfinite(maximum) &&
              step > 0 && std::isfinite(step) && pixels_per_step > 0 && std::isfinite(pixels_per_step) &&
              snap >= 0 && std::isfinite(snap) && precision >= -1 && unit.scale > 0 && std::isfinite(unit.scale)) ||
            (bool(unit.to_storage) != bool(unit.to_display)) ||
            (wrap && (!(maximum > minimum) || !std::isfinite(double(maximum) - double(minimum)))) ||
            (!choices.empty() && (choices.front() < minimum || choices.back() > maximum || wrap ||
             std::ranges::any_of(choices, [](T v){ return !std::isfinite(v); }) ||
             std::ranges::adjacent_find(choices, std::greater_equal<>{}) != choices.end())))
            throw std::invalid_argument("Invalid numeric input options");
    }

    T normalize(double v) const {
        const double lo = double(minimum), hi = double(maximum);
        if (!std::isfinite(v)) throw std::invalid_argument("Non-finite numeric value");
        if constexpr (std::integral<T>) v = std::round(v);
        if (wrap && (v < lo || v >= hi)) {
            const double period = hi - lo;
            v = std::fmod(v - lo, period);
            v += v < 0 ? hi : lo;
        }
        T result = v <= lo ? minimum : v >= hi ? maximum : static_cast<T>(v);
        if (wrap && result == maximum) result = minimum;
        if (choices.empty()) return result;
        auto it = std::ranges::lower_bound(choices, result);
        if (it == choices.end()) return choices.back();
        if (it == choices.begin()) return *it;
        return double(*it) - v < v - double(it[-1]) ? *it : it[-1];
    }

    T offset(T start, double steps, bool force_snap = false) const {
        if (!choices.empty()) {
            const auto index = std::ranges::lower_bound(choices, start) - choices.begin();
            const auto next = std::clamp(double(index) + std::trunc(steps), 0., double(choices.size() - 1));
            return choices[static_cast<std::size_t>(next)];
        }
        double v = unit.display(start) + steps * step;
        const double grid = force_snap ? step : snap;
        if (grid > 0) v = std::round(v / grid) * grid;
        const auto raw = unit.storage(v);
        return std::isfinite(raw) ? normalize(raw) : start;
    }

    std::optional<T> parse(std::u32string_view input) const {
        const auto first = input.find_first_not_of(U" \t\r\n");
        if (first == input.npos) return {};
        input = input.substr(first, input.find_last_not_of(U" \t\r\n") - first + 1);
        if (input.front() == U'+') {
            input.remove_prefix(1);
            if (input.empty() || input.front() == U'+' || input.front() == U'-') return {};
        }
        std::string s;
        for (auto ch : input) {
            if (ch > 127) return {};
            s.push_back(static_cast<char>(ch));
        }
        double val{};
        const auto end = s.data() + s.size();
        const auto [ptr, ec] = std::from_chars(s.data(), end, val);
        if (ec != std::errc{} || ptr != end || !std::isfinite(val)) return {};
        const double raw = unit.storage(val);
        if (!std::isfinite(raw)) return {};
        if constexpr (std::integral<T>) if (std::trunc(raw) != raw) return {};
        return normalize(raw);
    }

    std::string format(T value, bool edit = false) const {
        const auto v = unit.display(value);
        if (edit || (!formatter && precision < 0)) {
            if (unit.scale == 1 && !unit.to_display) return std::format("{}", value);
            return std::format("{}", v);
        }
        if (formatter) return formatter(v);
        auto s = std::format("{:.{}f}", v, precision);
        if (trim_zeros && precision > 0) {
            while (s.back() == '0') s.pop_back();
            if (s.back() == '.') s.pop_back();
        }
        return s;
    }
};

template<class T>
struct numeric_input_area : flipper<2> {
    using value_type = T;
private:
    struct arrow : arrow_elem<arrow> {
        numeric_input_area& field;
        int direction;
        arrow(scene& s, elem* parent, numeric_input_area& owner, int dir)
            : arrow_elem<arrow>(s, parent), field(owner), direction(dir) {
            this->interactivity = interactivity_flag::enabled;
        }
        float get_arrow_angle() const noexcept { return direction < 0 ? -math::pi : 0.f; }
        void on_pointer_button(events::event_context& ctx, const events::pointer_button_event& event) override {
            if (!ctx.is_target_or_bubble_phase() || event.key.as_mouse() != input_handle::mouse::LMB) return;
            if (event.key.action == input_handle::act::press && !this->is_disabled() && !field.is_disabled())
                field.begin_step(direction);
            // Capture on the field: reaching the limit may disable this arrow before release.
            ctx.consume(field);
        }
    };
    struct editor : text_edit {
        using text_edit::text_edit;
        numeric_input_area& field() const { return parent_ref<numeric_input_area, true>(); }
        void on_last_clicked_changed(bool focused) override {
            auto& area = field();
            if (area.mode_ != interaction::text) return;
            text_edit::on_last_clicked_changed(focused);
            if (!focused) {
                area.finish(valid_);
                return;
            }
            core_.reset_state();
            auto initial = area.options_.format(area.value_, true);
            initializing_ = true;
            apply_edit([&](std::u32string& s) { s.assign_range(initial); return true; });
            initializing_ = false;
            valid_ = true;
            action_select_all();
        }
        void on_changed() override {
            if (initializing_ || field().mode_ != interaction::text) return;
            auto value = field().options_.parse(get_text());
            valid_ = value.has_value();
            if (value) field().stage(*value);
            else set_input_invalid();
        }
        void action_enter() override {
            if (valid_) field().finish(true);
            else set_input_invalid();
        }
        events::dispatch_result on_esc() override { return field().on_esc(); }
        bool initializing_{}, valid_{true};
    };
    enum class interaction { idle, pressed, drag, step, text };
    interaction mode_{};
    numeric_options<T> options_{};
    T value_{}, pending_{};
    double steps_{};
    float last_x_{}, repeat_ticks_{};
    int direction_{};
    editor* edit_{};
    direct_label* label_{};
    arrow *less_{}, *more_{};
    react_flow::node_holder_pinned<react_flow::provider_cached<T>> output_;

    void refresh() {
        auto s = options_.format(pending_) + options_.unit.suffix;
        label_->set_tokenized_text({std::string_view{s}, typesetting::tokenize_tag::raw});
        if (options_.buttons) {
            const auto choices = options_.choices;
            less_->set_disabled(!options_.wrap && pending_ <= (choices.empty() ? options_.minimum : choices.front()));
            more_->set_disabled(!options_.wrap && pending_ >= (choices.empty() ? options_.maximum : choices.back()));
        }
    }
    void stage(T next) {
        if (pending_ == next) return;
        pending_ = next;
        refresh();
        if (options_.live) {
            output_->update_value(next);
            if (preview) preview(next);
        }
    }
    void finish(bool commit) {
        const auto old = std::exchange(mode_, interaction::idle);
        if (old == interaction::idle) return;
        if (old == interaction::step) util::update_erase(*this, update_channel::value_approach);
        if (old == interaction::text) {
            if (edit_->is_focused_key()) edit_->text_edit::on_last_clicked_changed(false);
            switch_to(0);
        } else set_focused_key(false);
        if (pending_ == value_) return;
        if (commit) {
            value_ = pending_;
            if (!options_.live) output_->update_value(value_);
            on_changed(value_);
        } else {
            pending_ = value_;
            refresh();
            if (options_.live) {
                output_->update_value(value_);
                if (cancelled) cancelled(value_);
            }
        }
    }
    void begin_step(int direction) {
        mode_ = interaction::step;
        set_focused_key(true);
        direction_ = direction;
        repeat_ticks_ = 24;
        util::update_insert(*this, update_channel::value_approach);
        stage(options_.offset(value_, direction));
    }
public:
    std::function<void(T)> preview, changed, cancelled;
    virtual void on_changed(T v) { if (changed) changed(v); }
    auto& get_provider() noexcept { return output_.node; }
    bool editing() const noexcept { return mode_ != interaction::idle; }
    void cancel_edit() { finish(false); }
    T get_current_value() const noexcept { return value_; }
    void step_by(int count) { if (!is_disabled()) set_value(options_.offset(value_, count)); }
    void set_value_no_propagate(T v) {
        if (editing()) return;
        v = options_.normalize(v);
        if (v == value_) return;
        pending_ = value_ = v;
        output_->update_value_quiet(v);
        refresh();
    }
    void set_value(T v) {
        if (editing()) return;
        const auto before = value_;
        set_value_no_propagate(v);
        if (value_ == before) return;
        output_->update_value(value_);
        on_changed(value_);
    }
    void configure(numeric_options<T> options) {
        options.validate();
        cancel_edit();
        options_ = std::move(options);
        less_->set_collapsed(!options_.buttons);
        more_->set_collapsed(!options_.buttons);
        pending_ = value_ = options_.normalize(value_);
        output_->update_value_quiet(value_);
        refresh();
    }
    void set_limits(T lo, T hi, T step) {
        auto opts = options_;
        opts.minimum = lo;
        opts.maximum = hi;
        opts.step = step;
        configure(std::move(opts));
    }
    void set_fit_type(label_fit_type type) {
        label_->set_fit_type(type);
    }
    void set_font_size(float px) {
        if (px <= 0.f) return;
        label_->set_fit_type(label_fit_type::fit);
        label_->set_font_size(px);
        edit_->set_font_size(px);
    }
    numeric_input_area(scene& s, elem* parent) : flipper<2>(s, parent) {
        interactivity = interactivity_flag::enabled;
        extend_focus_until_mouse_drop = true;
        set_relayout_boundary(true);
        auto& display = emplace<sequence>(0);
        display.set_layout_spec(layout::layout_specifier::fixed(layout::direction::horizontal));
        display.set_style();
        auto add_button = [&](int dir) {
            auto handle = display.create_back([](arrow& a) {
                a.config.margin = 2;
                util::sync_set_elem_style(a, style::family_variant::base_only);
            }, *this, dir);
            handle.cell().set_size(layout::aspect(.65f));
            return &handle.elem();
        };
        less_ = add_button(-1);
        display.create_back([this](direct_label& label) {
            label_ = &label;
            label.text_entire_align = align::pos::center;
            label.set_style();
            label.set_fit_type(label_fit_type::scl);
        }).cell().fill();
        more_ = add_button(1);
        edit_ = &emplace<editor>(1);
        edit_->set_view_type(text_edit_view_type::align_y);
        edit_->set_on_changed_interval(0);
        util::sync_set_elem_style(*edit_, style::family_variant::base_only);
        configure({});
    }
    bool update(float ticks) override {
        if (mode_ == interaction::step && (repeat_ticks_ -= ticks) <= 0) {
            repeat_ticks_ = 4;
            stage(options_.offset(pending_, direction_));
        }
        return elem::update(ticks);
    }
    void on_pointer_drag(events::event_context& ctx, const events::pointer_drag_event& event) override {
        if (!ctx.is_target_or_bubble_phase() || event.key.as_mouse() != input_handle::mouse::LMB) return;
        if (mode_ != interaction::pressed && mode_ != interaction::drag) return;
        ctx.consume(*this);
        const float x = event.local_delta().x;
        if (mode_ == interaction::pressed && std::abs(x) < 3.f) return;
        mode_ = interaction::drag;
        const bool precise = input_handle::matched(event.key.mode_bits, input_handle::mode::shift);
        steps_ += (x - last_x_) * (precise ? .1 : 1.) / options_.pixels_per_step;
        last_x_ = x;
        stage(options_.offset(value_, steps_, input_handle::matched(event.key.mode_bits, input_handle::mode::ctrl)));
    }
    void on_pointer_button(events::event_context& ctx, const events::pointer_button_event& event) override {
        elem::on_pointer_button(ctx, event);
        if (!ctx.is_target_or_bubble_phase() || event.key.as_mouse() != input_handle::mouse::LMB ||
            is_disabled() || mode_ == interaction::text) return;
        if (event.key.action == input_handle::act::press) {
            if (mode_ != interaction::step) {
                mode_ = interaction::pressed;
                set_focused_key(true);
                last_x_ = 0;
                steps_ = 0;
            }
        } else if (event.key.on_release()) {
            if (mode_ == interaction::pressed && options_.text_input && event.within_elem(ctx, *this)) {
                mode_ = interaction::text;
                set_focused_key(false);
                switch_to(1);
                ctx.consume(*edit_);
                return;
            }
            finish(true);
        }
        ctx.consume(*this);
    }
    void on_last_clicked_changed(bool focused) override {
        if (mode_ == interaction::text) return;
        if (!focused) cancel_edit();
    }
    void on_key(events::event_context& ctx, const events::key_event&) override {
        if (ctx.is_target_or_bubble_phase() && editing()) ctx.consume(*this);
    }
    events::dispatch_result on_esc() override {
        if (!editing()) return events::dispatch_result::unhandled;
        cancel_edit();
        return events::dispatch_result::handled;
    }
    bool set_disabled(bool disabled) override {
        if (disabled) cancel_edit();
        return elem::set_disabled(disabled);
    }
    void on_display_state_changed(bool shown, bool notified) override {
        if (!shown) cancel_edit();
        elem::on_display_state_changed(shown, notified);
    }
    style::cursor_style get_cursor_type(math::vec2) const noexcept override {
        style::cursor_style result{style::cursor_type::textarea};
        if (options_.wrap || pending_ > options_.minimum) result.push_dcor(style::cursor_decoration_type::to_left);
        if (options_.wrap || pending_ < options_.maximum) result.push_dcor(style::cursor_decoration_type::to_right);
        return result;
    }
};
}
