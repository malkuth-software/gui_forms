#include "print_settings_panel.hpp"
#include "../client_spanning_bounds.hpp"

#include "gui_forms/basic_controls.hpp"
#include "gui_forms/controls/combo_box.hpp"
#include "gui_forms/controls/numeric_up_down.hpp"
#include "gui_forms/delegate.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include <stxlib/optional.hpp>
#include "stxlib/rounding.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace gui_forms::detail {
namespace {

// The panel's layout in logical units: a column of captions, a column of
// fields, and the paper buttons beside them; the buttons at the foot.
constexpr double panel_width = 560.0;
constexpr double print_panel_height = 352.0;
constexpr double setup_panel_height = 268.0;
constexpr double caption_x = 20.0;
constexpr double caption_width = 120.0;
constexpr double field_x = 150.0;
constexpr double field_width = 130.0;
constexpr double row_height = 30.0;
constexpr double button_width = 100.0;
constexpr double button_height = 32.0;
constexpr double foot_inset = 48.0;
constexpr double letter_width_mm = 215.9;
constexpr double letter_height_mm = 279.4;
constexpr double a4_width_mm = 210.0;
constexpr double a4_height_mm = 297.0;

} // namespace

PrintSettingsPanel::PrintSettingsPanel(StableId stable_id, PrintDialogLabels labels, bool page_setup,
                                       HostPrintSettings start, std::vector<std::string> printers)
    : Panel(std::move(stable_id)), labels_(std::move(labels)), page_setup_(page_setup), start_(std::move(start)),
      printers_(std::move(printers)) {
    auto_scroll = false;
    border_style = BorderStyle::line;
}

PrintSettingsPanel::~PrintSettingsPanel() = default;

std::shared_ptr<Label> PrintSettingsPanel::add_label(const std::string& suffix, const std::string& text,
                                                     Rect bounds) {
    std::shared_ptr<Label> label =
        make_control<Label>(StableId(std::string(stable_id().value()) + "." + suffix), text);
    (*label).set_requested_bounds(bounds);
    placed_.push_back(label);
    add_child(label);
    return label;
}

std::shared_ptr<NumericUpDown> PrintSettingsPanel::add_number(const std::string& suffix,
                                                              const std::string& spoken_name, Rect bounds,
                                                              double minimum, double maximum, double value,
                                                              std::int32_t decimals) {
    std::shared_ptr<NumericUpDown> number =
        make_control<NumericUpDown>(StableId(std::string(stable_id().value()) + "." + suffix));
    (*number).set_range(minimum, maximum);
    (*number).decimal_places = static_cast<std::uint8_t>(decimals);
    (*number).increment = decimals > 0 ? 0.1 : 1.0;
    (*number).value = std::clamp(value, minimum, maximum);
    (*number).accessible_name = spoken_name;
    (*number).set_requested_bounds(bounds);
    placed_.push_back(number);
    add_child(number);
    return number;
}

std::shared_ptr<Button> PrintSettingsPanel::add_button(const std::string& suffix, const std::string& text,
                                                       Rect bounds) {
    std::shared_ptr<Button> button =
        make_control<Button>(StableId(std::string(stable_id().value()) + "." + suffix), text);
    (*button).set_requested_bounds(bounds);
    placed_.push_back(button);
    add_child(button);
    return button;
}

void PrintSettingsPanel::initialize_control_tree() {
    const Size size = panel_size();
    static_cast<void>(add_label("caption", page_setup_ ? labels_.page_setup_caption : labels_.print_caption,
                                Rect{caption_x, 12.0, size.width - 2.0 * caption_x, 28.0}));
    static_cast<void>(add_label("hint", labels_.paper_hint, Rect{caption_x, 44.0, size.width - 2.0 * caption_x, 26.0}));
    static_cast<void>(add_label("width-label", labels_.width, Rect{caption_x, 82.0, caption_width, row_height}));
    static_cast<void>(add_label("height-label", labels_.height, Rect{caption_x, 120.0, caption_width, row_height}));
    static_cast<void>(add_label("margin-label", labels_.margin, Rect{caption_x, 158.0, caption_width, row_height}));
    const HostPrintPaper& paper = start_.paper;
    width_ = add_number("width", labels_.width, Rect{field_x, 82.0, field_width, row_height},
                        HostPrintPaper::minimum_side_mm, HostPrintPaper::maximum_side_mm, paper.width_mm, 1);
    height_ = add_number("height", labels_.height, Rect{field_x, 120.0, field_width, row_height},
                         HostPrintPaper::minimum_side_mm, HostPrintPaper::maximum_side_mm, paper.height_mm, 1);
    margin_ = add_number("margin", labels_.margin, Rect{field_x, 158.0, field_width, row_height}, 0.0,
                         HostPrintPaper::maximum_margin_mm, paper.margin_mm, 1);
    const std::shared_ptr<Button> a4 = add_button("a4", labels_.a4, Rect{300.0, 82.0, 110.0, row_height});
    const std::shared_ptr<Button> letter = add_button("letter", labels_.letter, Rect{420.0, 82.0, 120.0, row_height});
    const std::shared_ptr<Button> swap =
        add_button("swap", labels_.swap_orientation, Rect{300.0, 120.0, 240.0, row_height});
    on((*a4).clicked(), *this, &PrintSettingsPanel::on_a4);
    on((*letter).clicked(), *this, &PrintSettingsPanel::on_letter);
    on((*swap).clicked(), *this, &PrintSettingsPanel::on_swap);
    if (!page_setup_) {
        static_cast<void>(add_label("printer-label", labels_.printer, Rect{caption_x, 202.0, caption_width, row_height}));
        printer_ = make_control<ComboBox>(StableId(std::string(stable_id().value()) + ".printer"));
        std::vector<std::string> names;
        names.reserve(printers_.size() + 1U);
        names.push_back(labels_.default_printer);
        std::size_t selected = 0U;
        for (const std::string& name : printers_) {
            if (name == start_.printer) {
                selected = names.size();
            }
            names.push_back(name);
        }
        (*printer_).items = std::move(names);
        (*printer_).selected_index = stxlib::Optional<std::size_t>::of(selected);
        (*printer_).accessible_name = labels_.printer;
        (*printer_).set_requested_bounds(Rect{field_x, 202.0, 390.0, row_height});
        placed_.push_back(printer_);
        add_child(printer_);
        static_cast<void>(add_label("copies-label", labels_.copies, Rect{caption_x, 240.0, caption_width, row_height}));
        copies_ = add_number("copies", labels_.copies, Rect{field_x, 240.0, field_width, row_height}, 1.0,
                             static_cast<double>(HostPrintSettings::maximum_copies),
                             static_cast<double>(start_.copies), 0);
    }
    const double foot = size.height - foot_inset;
    problem_ = add_label("problem", std::string(), Rect{caption_x, foot - 30.0, size.width - 2.0 * caption_x, 26.0});
    const std::shared_ptr<Button> ok = add_button("ok", page_setup_ ? labels_.ok : labels_.print,
                                                  Rect{size.width - caption_x - 2.0 * button_width - 8.0, foot,
                                                       button_width, button_height});
    const std::shared_ptr<Button> cancel = add_button(
        "cancel", labels_.cancel, Rect{size.width - caption_x - button_width, foot, button_width, button_height});
    on((*ok).clicked(), *this, &PrintSettingsPanel::on_ok);
    on((*cancel).clicked(), *this, &PrintSettingsPanel::on_cancel);
}

Size PrintSettingsPanel::panel_size() const noexcept {
    const Size size{panel_width, page_setup_ ? setup_panel_height : print_panel_height};
    return size;
}

HostPrintSettings PrintSettingsPanel::settings() const {
    HostPrintSettings settings = start_;
    settings.paper.width_mm = (*width_).value.read();
    settings.paper.height_mm = (*height_).value.read();
    settings.paper.margin_mm = (*margin_).value.read();
    if (!page_setup_) {
        const std::size_t selected = (*printer_).selected_index.read().value_or(0U);
        settings.printer = selected == 0U ? std::string() : std::string((*printer_).selected_text());
        settings.copies = static_cast<std::uint32_t>(stxlib::round_to_i64_saturated((*copies_).value.read()));
    }
    return settings;
}

Size PrintSettingsPanel::measure(Size available) {
    const Size size = panel_size();
    const Size wanted{std::min(size.width, available.width), std::min(size.height, available.height)};
    return wanted;
}

Size PrintSettingsPanel::measure_intrinsic(const LayoutConstraint&) {
    const Size size = panel_size();
    return size;
}

void PrintSettingsPanel::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    for (const Control::Ptr& child : placed_) {
        set_child_layout(child, (*child).requested_bounds());
    }
}

void PrintSettingsPanel::on_key_preview(KeyEvent& event) {
    if (event.action != KeyAction::down || event.modifiers != Modifier::none) {
        return;
    }
    if (event.physical_key == PhysicalKey::escape) {
        event.handled = true;
        gui_forms::detail::call_out_last(answered_, false);
    }
}

void PrintSettingsPanel::on_ok(ButtonBase&) {
    const HostPrintSettings chosen = settings();
    if (!valid_print_settings(chosen)) {
        (*problem_).text = labels_.margins_too_large;
        return;
    }
    gui_forms::detail::call_out_last(answered_, true);
}

void PrintSettingsPanel::on_cancel(ButtonBase&) {
    gui_forms::detail::call_out_last(answered_, false);
}

void PrintSettingsPanel::on_a4(ButtonBase&) {
    const bool landscape = (*width_).value.read() > (*height_).value.read();
    (*width_).value = landscape ? a4_height_mm : a4_width_mm;
    (*height_).value = landscape ? a4_width_mm : a4_height_mm;
}

void PrintSettingsPanel::on_letter(ButtonBase&) {
    const bool landscape = (*width_).value.read() > (*height_).value.read();
    (*width_).value = landscape ? letter_height_mm : letter_width_mm;
    (*height_).value = landscape ? letter_width_mm : letter_height_mm;
}

void PrintSettingsPanel::on_swap(ButtonBase&) {
    const double width = (*width_).value.read();
    (*width_).value = (*height_).value.read();
    (*height_).value = width;
}

namespace {

// The first control in `root`'s subtree, `root` first, that can take focus
// now: eligible for input and focusable.
// recursion-bound: maximum_control_tree_depth; stack 64 bytes per level
Control::Ptr first_focus_candidate(const Control::Ptr& root) {
    if (!root) {
        return {};
    }
    if ((*root).eligible_for_input() && (*root).focusable.read()) {
        return root;
    }
    for (const Control::Ptr& child : (*root).children()) {
        Control::Ptr found = first_focus_candidate(child);
        if (found) {
            return found;
        }
    }
    return {};
}

} // namespace

Control::Ptr PrintSettingsPanel::first_field() const {
    Control::Ptr width = width_;
    return first_focus_candidate(width);
}

PrintSettingsLayer::PrintSettingsLayer(StableId stable_id) : Panel(std::move(stable_id)) {
    set_paint_plane(PaintPlane::overlay);
    auto_scroll = false;
    border_style = BorderStyle::none;
    set_background(Color::rgba(0, 0, 0, 0));
}

void PrintSettingsLayer::arrange(Rect final_bounds) {
    arrange_self(gui_forms::detail::client_spanning_bounds(*this, final_bounds));
    const Rect client = client_rectangle();
    const std::vector<Control::Ptr> children = snapshot_layout_children();
    for (const Control::Ptr& child : children) {
        if (!is_current_layout_child(child)) {
            continue;
        }
        // Held: the layer holds only its library-made panel, whose measure
        // runs no application code.
        const Size wanted = gui_forms::detail::call_out_held_to(&Control::measure, *child,
                                                                Size{client.width, client.height});
        const double width = std::min(wanted.width, client.width);
        const double height = std::min(wanted.height, client.height);
        set_child_layout(child, Rect{client.x + std::floor((client.width - width) * 0.5),
                                     client.y + std::floor((client.height - height) * 0.5), width, height});
    }
}

void PrintSettingsLayer::on_mouse_down(MouseEventArgs& arguments) {
    arguments.handled = true;
    Control::on_mouse_down(arguments);
}

void PrintSettingsLayer::on_mouse_up(MouseEventArgs& arguments) {
    arguments.handled = true;
    Control::on_mouse_up(arguments);
}

} // namespace gui_forms::detail
