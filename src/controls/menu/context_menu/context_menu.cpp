#include "../../client_spanning_bounds.hpp"
#include "../../../core/collections/array.hpp"
#include "gui_forms/components/context_menu/context_menu.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/detail/fail_fast_gate.hpp"

#include "../menu_utilities.hpp"

#include "gui_forms/basic_controls.hpp"
#include "gui_forms/engine/motion_value/motion_value.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "context_menu_ic_checks.hpp"
#include "../../../core/failure/fail_fast.hpp"
#include "../../../core/surface_root/focus_scope_teardown.hpp"

#include <array>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace gui_forms {
namespace ic = detail::ic::context_menu;

using namespace menu_detail;

namespace {

// The nearest theme override on `control` or an ancestor, or none: the theme
// a menu opened from it is drawn in, though the menu's layer and panels are
// overlay roots (or Popup windows' content), which would take the window's.
[[nodiscard]] std::shared_ptr<const Theme> invoker_theme_override(const Control::Ptr& control) {
    std::shared_ptr<const Theme> theme{};
    Control::Ptr ancestor = control;
    while (ancestor && !theme) {
        theme = (*ancestor).theme_override();
        ancestor = (*ancestor).parent();
    }
    return theme;
}

// The one character a text event types, or none when it types several, is
// malformed or is still composing.
[[nodiscard]] stxlib::Optional<char32_t> typed_character(
    const TextInputEvent& event) noexcept {
    if (event.composing || event.text_utf8.empty()) {
        return stxlib::Optional<char32_t>::none();
    }
    const Utf8ValidationResult validation = validate_utf8(event.text_utf8);
    if (!validation.valid() || validation.scalar_count != 1U) {
        return stxlib::Optional<char32_t>::none();
    }
    const std::string_view text = event.text_utf8;
    const char32_t lead = static_cast<unsigned char>(text[0]);
    char32_t scalar = lead;
    if (text.size() == 2U) {
        scalar = lead & 0x1FU;
    } else if (text.size() == 3U) {
        scalar = lead & 0x0FU;
    } else if (text.size() == 4U) {
        scalar = lead & 0x07U;
    }
    for (std::size_t offset = 1U; offset < text.size(); ++offset) {
        scalar = (scalar << 6U) |
                 (static_cast<char32_t>(static_cast<unsigned char>(text[offset])) & 0x3FU);
    }
    return stxlib::Optional<char32_t>::of(scalar);
}

} // namespace

struct ContextMenu::Impl final : public LibraryAllocated {
    class MenuLayer;
    class MenuPanel;
    class PopupFrame;
    class MenuRow;

    // What the controls of one open menu (layer, panels, rows) reach the
    // menu through (state hunt S3): those controls are shared and may be
    // held past the close by a tree walk, a C ABI handle or an inspection,
    // so they keep this link, never the Impl itself. The close and the
    // menu's destruction clear `impl`; each control also checks that it is
    // still the one in its slot before it acts.
    struct OpenLink final {
        Impl* impl{};
    };

    struct PanelState final {
        std::shared_ptr<MenuPanel> panel;
        // The panel's face in the owner's client coordinates, wherever it
        // is shown.
        Rect face{};
        // Shown in the owner's warm Popup window of the panel's depth
        // (frame holds it there), else on the overlay layer.
        std::shared_ptr<PopupFrame> frame;
        bool in_popup{};
        std::vector<std::shared_ptr<MenuRow>> rows;
        const std::vector<MenuSnapshot>* items{};
        std::optional<std::size_t> parent_index;
        std::optional<std::size_t> child_source_index;
        double scroll_offset{};
        double content_height{};
        double viewport_height{};
        double width{};
    };

    explicit Impl(ContextMenu& public_owner) : owner(public_owner) {}
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;
    // Marks the menu destroyed for a call still running inside it (see
    // destroyed below).
    ~Impl() {
        *destroyed = true;
        unlink();
    }

    // Lets go of the open menu's controls: none reaches the menu again.
    void unlink() noexcept {
        if (link) {
            (*link).impl = nullptr;
        }
        link.reset();
    }

    [[nodiscard]] double text_scale() const noexcept {
        return (window != nullptr) ? (*window).presentation_settings().text_scale : 1.0;
    }

    class MenuLayer final : public Panel {
    public:
        MenuLayer(StableId id, Impl& impl) : Panel(std::move(id)), link_(impl.link) {
            // The menu places its panels itself (Control's clip, not a
            // Windows Forms panel's contain): a panel past the layer is
            // never scaled, and never scrolled (auto_scroll is on by
            // default).
            viewport_fit = ViewportFit{OverflowAnswer::clip};
            auto_scroll = false;
            set_paint_plane(PaintPlane::overlay);
            border_style = BorderStyle::none;
            set_background(Color::rgba(0, 0, 0, 0));
        }

        // Over the whole client at each layout (client_spanning_bounds).
        void arrange(Rect final_bounds) override {
            Panel::arrange(detail::client_spanning_bounds(*this, final_bounds));
        }

        // The menu's owner sees a pointer event on the layer first (a menu
        // bar switching menus); otherwise a press outside the panels closes
        // the menu. The layer's leave reaches no owner.
        void on_mouse_down(MouseEventArgs& arguments) override {
            if (!offer_outside(arguments) && arguments.button != PointerButton::none) {
                if (Impl* const impl = live()) {
                    (*impl).close();
                }
                arguments.handled = true;
            }
            Control::on_mouse_down(arguments);
        }

        void on_mouse_up(MouseEventArgs& arguments) override {
            static_cast<void>(offer_outside(arguments));
            Control::on_mouse_up(arguments);
        }

        void on_mouse_move(MouseEventArgs& arguments) override {
            static_cast<void>(offer_outside(arguments));
            Control::on_mouse_move(arguments);
        }

        void on_mouse_wheel(MouseEventArgs& arguments) override {
            static_cast<void>(offer_outside(arguments));
            Control::on_mouse_wheel(arguments);
        }

        // Whether the owner's handler took the event (it is then handled).
        bool offer_outside(MouseEventArgs& arguments) {
            Impl* const impl = live();
            if (impl == nullptr || !(*impl).outside_pointer_handler) {
                return false;
            }
            const PointerEvent event = pointer_event_of(arguments);
            // Nothing of the layer is read after the handler (the arguments
            // are the caller's): held for the call.
            const bool taken = detail::call_out_held_relaying("context_menu.outside_pointer",
                                                            (*impl).outside_pointer_handler, event);
            if (taken) {
                arguments.handled = true;
            }
            return taken;
        }

        // While the panels show in Popup windows the layer holds the
        // owner's focus (a Popup never takes it) and passes keys and text
        // to the Popup whose panel has the menu's focus.
        void on_key_down(KeyEventArgs& arguments) override {
            Control::on_key_down(arguments);
            forward(arguments, KeyAction::down);
        }

        void on_key_up(KeyEventArgs& arguments) override {
            Control::on_key_up(arguments);
            forward(arguments, KeyAction::up);
        }

        // A key no subscriber handled goes to the open menu.
        void forward(KeyEventArgs& arguments, KeyAction action) {
            if (arguments.handled || arguments.released_by_deactivation) {
                return;
            }
            Impl* const impl = live();
            if (impl != nullptr && (*impl).forward_key(key_event_of(arguments, action))) {
                arguments.handled = true;
            }
        }

        void on_text_input(TextInputEvent& event) override {
            Impl* const impl = live();
            if (impl != nullptr && (*impl).forward_text(event)) {
                event.handled = true;
            }
        }

        // Transparent: the layer only takes outside clicks and keys, so
        // opening a menu damages the menu's panels, not the whole client.
        [[nodiscard]] bool paints_content() const noexcept override {
            return false;
        }

        [[nodiscard]] SemanticDescriptor semantic_descriptor() const override {
            SemanticDescriptor descriptor;
            descriptor.exposed = false;
            descriptor.include_descendants = true;
            return descriptor;
        }

    private:
        // The open menu while this is its layer, else null.
        [[nodiscard]] Impl* live() const noexcept {
            Impl* const impl = link_ ? (*link_).impl : nullptr;
            return impl != nullptr && (*impl).layer.get() == this ? impl : nullptr;
        }

        std::shared_ptr<OpenLink> link_;
    };

    class MenuPanel final : public Panel {
    public:
        MenuPanel(StableId id, Impl& impl, std::size_t depth)
            : Panel(std::move(id)), link_(impl.link), depth_(depth) {
            // It places its rows itself and scrolls them: never scaled, and
            // never scrolled by ScrollableControl (auto_scroll is on by
            // default).
            viewport_fit = ViewportFit{OverflowAnswer::clip};
            auto_scroll = false;
            focusable = true;
            set_paint_plane(PaintPlane::overlay);
            // The theme's popup family, the one surface every popup
            // resolves from (gui-study item 36), per colour scheme.
            visual_role = ControlVisualRole::popup;
            border_style = BorderStyle::line;
        }

        // The panel overlaps the window's content, so it casts the theme's
        // overlay shadow (owner decision RB-37) from its square face before
        // painting the face.
        void on_paint(Painter& painter, Rect local_damage) override {
            if (shadow_) {
                PartPaint shadow;
                shadow.role = PartRole::shadow;
                shadow.family = ControlVisualRole::popup;
                shadow.bounds = local_bounds();
                shadow.corner_radius.set(0.0);
                paint_part(painter, *this, shadow);
            }
            Panel::on_paint(painter, local_damage);
            // The icon gutter, inside the border and under the rows, which
            // paint over it as children; a row's hot plate covers it.
            const Rect bounds = local_bounds();
            PartPaint gutter;
            gutter.family = ControlVisualRole::menu_item;
            gutter.role = PartRole::well;
            gutter.control_type = menu_item_control_type;
            gutter.key.set(PartKey{menu_gutter_part, {}, {}});
            gutter.bounds = {menu_border, menu_border, menu_gutter_width,
                             std::max(0.0, bounds.height - menu_border * 2.0)};
            paint_part(painter, *this, gutter);
        }

        // Whether the panel casts its shadow (true until changed): an opaque
        // Popup window holds the face alone (owner, 2026-11-08: Q-S2 (b)).
        void set_shadow(const bool cast) noexcept {
            if (shadow_ == cast) {
                return;
            }
            shadow_ = cast;
            invalidate_if_alive(Dirty::layout | Dirty::paint);
        }

        [[nodiscard]] Insets visual_outsets() const noexcept override {
            const Insets panel = Panel::visual_outsets();
            if (!shadow_) {
                return panel;
            }
            const Insets shadow = overlay_shadow_outsets(*this);
            const Insets result{std::max(panel.left, shadow.left), std::max(panel.top, shadow.top),
                                std::max(panel.right, shadow.right), std::max(panel.bottom, shadow.bottom)};
            return result;
        }

        void on_mouse_wheel(MouseEventArgs& arguments) override {
            Impl* const impl = live();
            if (impl != nullptr && arguments.wheel_delta.y != 0.0) {
                (*impl).scroll(depth_, arguments.wheel_delta.y > 0.0 ? -3 : 3);
                arguments.handled = true;
            }
            Control::on_mouse_wheel(arguments);
        }

        void on_mouse_down(MouseEventArgs& arguments) override {
            if (arguments.button != PointerButton::none) {
                arguments.handled = true;
            }
            Control::on_mouse_down(arguments);
        }

        // A move over an inert row (a separator, a disabled command), which
        // takes no input and so lets the panel be hit: the row's move all
        // the same, so resting there closes another row's submenu as
        // resting on any row does. Moves over the panel's border and over
        // input-taking rows are not the panel's.
        void on_mouse_move(MouseEventArgs& arguments) override {
            Impl* const impl = live();
            const std::optional<std::size_t> row =
                impl != nullptr ? (*impl).inert_row_at(depth_, arguments.window_position) : std::nullopt;
            if (row.has_value()) {
                (*impl).pointer_moved(depth_, *row, arguments.window_position);
                arguments.handled = true;
            }
            Control::on_mouse_move(arguments);
        }

        void on_pointer_bubble(PointerEvent& event) override {
            Impl* const impl = live();
            if (impl != nullptr && !event.handled && event.action == PointerAction::wheel &&
                event.wheel_delta.y != 0.0) {
                (*impl).scroll(depth_, event.wheel_delta.y > 0.0 ? -3 : 3);
                event.handled = true;
            }
        }

        void on_key_down(KeyEventArgs& arguments) override {
            Control::on_key_down(arguments);
            Impl* const impl = live();
            if (arguments.handled || impl == nullptr) {
                return;
            }
            if (arguments.physical_key == PhysicalKey::down || arguments.physical_key == PhysicalKey::home) {
                (*impl).focus_edge(depth_, false);
            } else if (arguments.physical_key == PhysicalKey::up || arguments.physical_key == PhysicalKey::end) {
                (*impl).focus_edge(depth_, true);
            } else if (arguments.physical_key == PhysicalKey::left || arguments.physical_key == PhysicalKey::right) {
                // Toward the reading end moves on: Right left to right,
                // Left right to left.
                const std::uint32_t onward = (*impl).right_to_left ? PhysicalKey::left : PhysicalKey::right;
                static_cast<void>((*impl).navigate_root(arguments.physical_key == onward ? 1 : -1));
            } else if (arguments.physical_key == PhysicalKey::escape) {
                (*impl).close();
            } else {
                return;
            }
            arguments.handled = true;
        }

        // A plain letter in an open menu acts as that item's mnemonic, as in
        // a native Windows menu; Alt is not needed.
        void on_text_input(TextInputEvent& event) override {
            Impl* const impl = live();
            if (impl == nullptr) {
                return;
            }
            const stxlib::Optional<char32_t> character = typed_character(event);
            if (character.present() && (*impl).type_mnemonic(depth_, std::nullopt, *character.value())) {
                event.handled = true;
            }
        }

        [[nodiscard]] SemanticDescriptor semantic_descriptor() const override {
            SemanticDescriptor descriptor;
            descriptor.role = SemanticRole::menu;
            descriptor.name = "menu";
            descriptor.exposed = true;
            descriptor.include_descendants = true;
            return descriptor;
        }

    private:
        // The open menu while this is its panel at depth_, else null.
        [[nodiscard]] Impl* live() const noexcept {
            Impl* const impl = link_ ? (*link_).impl : nullptr;
            const bool placed = impl != nullptr && depth_ < (*impl).panels.size() &&
                                (*impl).panels[depth_].panel.get() == this;
            return placed ? impl : nullptr;
        }

        std::shared_ptr<OpenLink> link_;
        std::size_t depth_{};
        bool shadow_{true};
    };

    // The client of one Popup window: holds its panel at the panel's face,
    // inset by the shadow's outsets, and reveals it when shown (the pop and
    // slide: the face grows from pop_start of its height to all of it while
    // sliding slide_distance toward its final place, over reveal_duration;
    // reduced motion shows it at once). Kept per depth for the menu's life.
    class PopupFrame final : public Control {
    public:
        static constexpr double pop_start = 0.85;
        static constexpr double slide_distance = 6.0;
        static constexpr FrameInterval reveal_duration = std::chrono::milliseconds(120);

        explicit PopupFrame(StableId id)
            : Control(std::move(id)),
              reveal_(*this, MotionCurve::timed(reveal_duration, MotionEasing::smoothstep), 1.0) {
            set_paint_plane(PaintPlane::overlay);
            // The shadow round the panel takes no input: the host passes a
            // point there to the window beneath.
            hit_test_transparent = true;
            reveal_.set_listener(MotionListener::bind<PopupFrame, &PopupFrame::on_reveal>(*this));
        }

        // Makes `panel` the frame's one child, at `face` (frame coordinates)
        // once revealed.
        void hold(const std::shared_ptr<MenuPanel>& panel, Rect face) {
            release();
            panel_ = panel;
            face_ = face;
            (*this).add_child(panel);
            reveal_.jump_to(1.0);
            place();
        }

        // Starts the reveal; `upward` slides from below (a panel placed
        // above its anchor). The frame must show in its window, whose clock
        // moves it; a detached frame shows the panel at once.
        void reveal(bool upward) {
            upward_ = upward;
            reveal_.jump_to(0.0);
            if (reveal_.animate_to(1.0) != MotionStart::started) {
                reveal_.jump_to(1.0);
            }
            place();
        }

        // Takes the panel out, leaving the frame empty.
        void release() noexcept {
            reveal_.finish();
            const std::shared_ptr<MenuPanel> panel = std::move(panel_);
            panel_.reset();
            if (panel && (*panel).parent().get() == this) {
                try {
                    static_cast<void>((*this).remove_child((*panel).runtime_id()));
                } catch (...) {
                }
            }
        }

        [[nodiscard]] SemanticDescriptor semantic_descriptor() const override {
            SemanticDescriptor descriptor;
            descriptor.exposed = false;
            descriptor.include_descendants = true;
            return descriptor;
        }

    private:
        void on_reveal(const MotionStep& step) {
            static_cast<void>(step);
            place();
        }

        void place() {
            if (!panel_) {
                return;
            }
            const double progress = std::clamp(reveal_.current(), 0.0, 1.0);
            const double height = face_.height * (pop_start + (1.0 - pop_start) * progress);
            const double slide = slide_distance * (1.0 - progress);
            const double y = upward_ ? face_.y + face_.height - height + slide : face_.y - slide;
            (*panel_).set_requested_bounds({face_.x, y, face_.width, height});
        }

        MotionValue reveal_;
        std::shared_ptr<MenuPanel> panel_{};
        Rect face_{};
        bool upward_{};
    };

    class MenuRow final : public Control {
    public:
        MenuRow(StableId id, Impl& impl, std::size_t depth, std::size_t index,
                const MenuSnapshot& item)
            : Control(std::move(id)), link_(impl.link), depth_(depth), index_(index),
              item_(row_item(item)), enabled_item_(snapshot_enabled(item)) {
            set_paint_plane(PaintPlane::overlay);
            enabled = item.kind != MenuItemKind::separator && enabled_item();
            focusable = item.kind != MenuItemKind::separator && enabled_item();
            cursor = item.kind != MenuItemKind::separator && enabled_item() ? stxlib::Optional<CursorKind>::of(CursorKind::hand)
                                                                            : stxlib::Optional<CursorKind>::none();
        }

        [[nodiscard]] bool enabled_item() const noexcept {
            return enabled_item_;
        }

        void set_hot(bool hot) {
            if (hot_ == hot) {
                return;
            }
            hot_ = hot;
            invalidate(Dirty::paint);
        }

        // The row's submenu opened or closed: its open plate and expanded
        // state change.
        void submenu_changed() { invalidate(Dirty::paint | Dirty::semantics); }

        void on_paint(Painter& painter, Rect) override {
            const Rect bounds{0.0, 0.0, committed_arranged_bounds().width,
                              committed_arranged_bounds().height};
            const BasicControlStyle style;
            // The gutters, marks and chevron follow the text scale, as the
            // label's font and the row's height do (audit N111); the
            // plate's 2 by 1 inset is the edge and stays.
            Impl* const impl = live();
            // A row of a menu that closed paints nothing.
            if (impl == nullptr) {
                return;
            }
            mirrored_ = (*impl).right_to_left;
            const double scale = (*impl).text_scale();
            const double label_left = menu_label_left * scale;
            // The separator rule, the hot plate, the check or radio mark,
            // the label and the submenu chevron are menu item parts the
            // theme's engine draws; a row is hot while hot or focused and
            // disabled with its item.
            AnatomyStateSet states{};
            if (hot_ || focused_) {
                states.insert(AnatomyState::hot);
            }
            if (!enabled_item()) {
                states.insert(AnatomyState::disabled);
            }
            const bool submenu_shown = item_.kind == MenuItemKind::submenu && (*impl).submenu_open(depth_, index_);
            if (submenu_shown) {
                states.insert(AnatomyState::open);
            }
            if (item_.kind == MenuItemKind::separator) {
                // The panel's divider, as the two-pane application menu
                // draws it: a menu item's own rule is its border, which is
                // clear (items are flat at rest), so it would not show.
                PartPaint rule;
                rule.family = ControlVisualRole::panel;
                rule.role = PartRole::divider;
                rule.bounds = {label_left, bounds.height * .5 - 0.5,
                               std::max(1.0, bounds.width - label_left - 7.0 * scale), 1.0};
                paint_part(painter, *this, rule);
                return;
            }
            // The row's face is the menu strip's `menu_item` part, painted
            // in every state and keyed by the item, so that the engine's
            // built-in rule draws the designed hover: the dithered bulge,
            // flat at rest and rising while the row is hot (RB 15, GIVEN
            // D3-1); a row whose submenu shows keeps the open plate.
            PartPaint plate;
            plate.family = ControlVisualRole::menu_item;
            plate.role = PartRole::face;
            plate.bounds = {2.0, 1.0, std::max(0.0, bounds.width - 4.0),
                            std::max(0.0, bounds.height - 2.0)};
            plate.states = states;
            plate.control_type = menu_item_control_type;
            plate.key.set(PartKey{menu_item_part, item_.stable_id, {}});
            paint_part(painter, *this, plate);
            const bool checked = (item_.kind == MenuItemKind::check || item_.kind == MenuItemKind::radio) &&
                                 item_.command_state.checked;
            if (item_.image.value != 0U && !checked) {
                // The item's icon in the gutter, centred on the row.
                PartPaint icon;
                icon.family = ControlVisualRole::menu_item;
                icon.role = PartRole::icon;
                icon.states = states;
                icon.image = item_.image;
                const double icon_size = menu_icon_size * scale;
                icon.bounds = row_side({menu_icon_left * scale, std::floor((bounds.height - icon_size) * 0.5),
                                        icon_size, icon_size});
                paint_part(painter, *this, icon);
            }
            if (checked) {
                PartPaint mark;
                mark.family = ControlVisualRole::menu_item;
                mark.role = PartRole::indicator;
                mark.states = states;
                mark.states.insert(AnatomyState::checked);
                // Centred on the row, in the icon gutter.
                if (item_.kind == MenuItemKind::check) {
                    mark.mark = PartMark::check;
                    mark.bounds = row_side({7.0 * scale, std::floor((bounds.height - 14.0 * scale) * 0.5),
                                            14.0 * scale, 14.0 * scale});
                } else {
                    mark.mark = PartMark::radio_dot;
                    mark.bounds = row_side({9.0 * scale, std::floor((bounds.height - 12.0 * scale) * 0.5),
                                            12.0 * scale, 12.0 * scale});
                }
                paint_part(painter, *this, mark);
            }
            const FontSpec font = effective_font(menu_label_font(item_));
            const double baseline = std::max(font.size,
                                              bounds.height * 0.5 + font.size * 0.35);
            const std::string display_text = menu_display_text(item_.text);
            PartPaint label;
            label.family = ControlVisualRole::menu_item;
            label.role = PartRole::label;
            label.states = states;
            label.text = lend_paint_text(display_text);
            label.font = font;
            // A destructive command's red ink, provisionally an authored
            // colour until the theme has a text tone for it (asked).
            if (item_.command_state.destructive) {
                label.authored_foreground.set(menu_ink(item_, style));
            }
            const double label_width = std::max(0.0, bounds.width - label_left);
            if (mirrored_) {
                // Right-aligned against the gutter, which is on the right.
                const Size label_size = painter.measure_text_utf8(display_text, font);
                const double shown = std::min(label_size.width, label_width);
                paint_text_part_at(painter, *this, label, {bounds.width - label_left - shown, baseline}, shown);
            } else {
                paint_text_part_at(painter, *this, label, {label_left, baseline}, label_width);
            }
            if (!item_.command_state.shortcut.empty()) {
                const FontSpec shortcut_font = effective_font(menu_shortcut_font());
                const Size size = painter.measure_text_utf8(
                    item_.command_state.shortcut, shortcut_font);
                PartPaint shortcut;
                shortcut.family = ControlVisualRole::menu_item;
                shortcut.role = PartRole::label;
                shortcut.tone = PartTextTone::secondary;
                shortcut.states = states;
                shortcut.text = lend_paint_text(item_.command_state.shortcut);
                shortcut.font = shortcut_font;
                shortcut.measured_text.set(size);
                // Right-aligned in the shortcut column, before the chevron's
                // trailing space.
                const double shortcut_x =
                    std::max(label_left + 4.0 * scale, bounds.width - size.width - menu_trailing * scale);
                const Rect column = row_side({shortcut_x, 0.0, size.width, bounds.height});
                paint_text_part_at(painter, *this, shortcut, {column.x, baseline}, size.width);
            }
            if (item_.kind == MenuItemKind::submenu) {
                PartPaint chevron;
                chevron.family = ControlVisualRole::menu_item;
                chevron.role = PartRole::disclosure;
                chevron.mark = mirrored_ ? PartMark::chevron_left : PartMark::chevron_right;
                chevron.bounds = row_side({bounds.width - 18.0 * scale, std::floor((bounds.height - 8.0 * scale) * 0.5),
                                           8.0 * scale, 8.0 * scale});
                chevron.states = states;
                paint_part(painter, *this, chevron);
            }
        }

        // A part laid out from the row's left, on the side it shows: the
        // whole row mirrors for a right-to-left menu (gutter and marks at
        // the right, shortcut column and chevron at the left).
        [[nodiscard]] Rect row_side(Rect laid) const {
            const Rect bounds = committed_arranged_bounds();
            const Rect frame{0.0, 0.0, bounds.width, bounds.height};
            const Rect side = mirrored_ ? horizontally_mirrored(laid, frame) : laid;
            return side;
        }

        // An inert row (a separator, a disabled command) is not enabled, so
        // hit testing passes it by: its moves reach the panel instead
        // (MenuPanel::on_mouse_move).
        void on_mouse_move(MouseEventArgs& arguments) override {
            Impl* const impl = live();
            if (impl == nullptr) {
                Control::on_mouse_move(arguments);
                return;
            }
            (*impl).pointer_moved(depth_, index_, arguments.window_position);
            arguments.handled = true;
            Control::on_mouse_move(arguments);
        }

        void on_mouse_down(MouseEventArgs& arguments) override {
            Impl* const impl = live();
            if (impl != nullptr && item_.kind != MenuItemKind::separator && arguments.button == PointerButton::primary) {
                pressed_ = true;
                (*impl).hover(depth_, index_);
                arguments.handled = true;
            }
            Control::on_mouse_down(arguments);
        }

        void on_mouse_up(MouseEventArgs& arguments) override {
            if (item_.kind != MenuItemKind::separator && arguments.button == PointerButton::primary) {
                const bool invoke = pressed_ && absolute_bounds().contains(arguments.window_position);
                pressed_ = false;
                Impl* const impl = live();
                if (invoke && impl != nullptr) {
                    (*impl).activate(depth_, index_);
                }
                arguments.handled = true;
            }
            Control::on_mouse_up(arguments);
        }

        void on_mouse_leave() override {
            if (item_.kind != MenuItemKind::separator) {
                pressed_ = false;
            }
            Control::on_mouse_leave();
        }

        void on_key_down(KeyEventArgs& arguments) override {
            Control::on_key_down(arguments);
            Impl* const impl = live();
            if (arguments.handled || !focused_ || impl == nullptr) {
                return;
            }
            // The keyboard takes over: a row the pointer rested on no
            // longer opens or closes a submenu when its delay elapses.
            (*impl).cancel_settle();
            // A right-to-left menu opens submenus to the left: Left opens
            // one and Right closes it (WinForms' RightToLeft menus).
            const std::uint32_t onward = (*impl).right_to_left ? PhysicalKey::left : PhysicalKey::right;
            const std::uint32_t backward = (*impl).right_to_left ? PhysicalKey::right : PhysicalKey::left;
            if (arguments.physical_key == PhysicalKey::down) {
                (*impl).move_focus(depth_, index_, 1);
            } else if (arguments.physical_key == PhysicalKey::up) {
                (*impl).move_focus(depth_, index_, -1);
            } else if (arguments.physical_key == PhysicalKey::home) {
                (*impl).focus_edge(depth_, false);
            } else if (arguments.physical_key == PhysicalKey::end) {
                (*impl).focus_edge(depth_, true);
            } else if (arguments.physical_key == onward) {
                if (item_.kind == MenuItemKind::submenu) {
                    (*impl).open_submenu(depth_, index_, true);
                } else if (depth_ == 0U) {
                    static_cast<void>((*impl).navigate_root(1));
                }
            } else if (arguments.physical_key == backward) {
                (*impl).close_submenu(depth_);
            } else if (arguments.physical_key == PhysicalKey::enter ||
                       arguments.physical_key == PhysicalKey::space) {
                (*impl).activate(depth_, index_);
            } else if (arguments.physical_key == PhysicalKey::escape) {
                (*impl).close();
            } else {
                return;
            }
            arguments.handled = true;
        }

        void on_text_input(TextInputEvent& event) override {
            Impl* const impl = live();
            if (!focused_ || impl == nullptr) {
                return;
            }
            (*impl).cancel_settle();
            const stxlib::Optional<char32_t> character = typed_character(event);
            if (character.present() && (*impl).type_mnemonic(depth_, index_, *character.value())) {
                event.handled = true;
            }
        }

        void on_focus_changed(bool focused) override {
            focused_ = focused;
            set_hot(focused);
            Impl* const impl = live();
            if (focused && impl != nullptr) {
                // Focus given to the row directly (a screen reader's or a
                // model's focus action): the owner's keys follow it.
                (*impl).focus_depth = depth_;
                (*impl).ensure_visible(depth_, index_);
            }
            invalidate(Dirty::paint | Dirty::semantics);
        }

        [[nodiscard]] SemanticDescriptor semantic_descriptor() const override {
            SemanticDescriptor descriptor;
            descriptor.role = item_.kind == MenuItemKind::separator
                ? SemanticRole::separator : SemanticRole::menu_item;
            descriptor.name = menu_display_text(item_.text);
            descriptor.access_key = mnemonic_access_key(item_.text);
            descriptor.description = item_.command_state.description;
            // The chord the item shows, published as its shortcut (UIA's
            // AcceleratorKey, AppKit's menu item key; gui-study item 3)
            // rather than in its description, so it is spoken once.
            if (!item_.command_state.shortcut.empty()) {
                descriptor.shortcuts.push_back(item_.command_state.shortcut);
            }
            if (!enabled_item() && !item_.command_state.availability_reason.empty()) {
                if (!descriptor.description.empty()) {
                    descriptor.description += " · ";
                }
                descriptor.description += item_.command_state.availability_reason;
            } else if (!enabled_item() &&
                       item_.kind == MenuItemKind::submenu) {
                if (!descriptor.description.empty()) {
                    descriptor.description += " · ";
                }
                descriptor.description += "No commands are currently available";
            }
            // A check or radio item can be checked whether or not it is now;
            // a command item while its command is checked.
            const bool can_check = item_.kind == MenuItemKind::check || item_.kind == MenuItemKind::radio ||
                                   item_.command_state.checked;
            if (can_check) {
                descriptor.states |= SemanticState::checkable;
            }
            if (item_.command_state.checked) {
                descriptor.states |= SemanticState::checked;
            }
            Impl* const impl = live();
            if (item_.kind == MenuItemKind::submenu && impl != nullptr &&
                (*impl).submenu_open(depth_, index_)) {
                descriptor.states |= SemanticState::expanded;
            }
            descriptor.exposed = true;
            descriptor.actions = !enabled_item()
                ? std::vector<SemanticAction>{}
                : item_.kind == MenuItemKind::submenu
                ? std::vector<SemanticAction>{SemanticAction::focus,
                                              SemanticAction::expand,
                                              SemanticAction::collapse}
                : item_.kind == MenuItemKind::separator
                    ? std::vector<SemanticAction>{}
                    : std::vector<SemanticAction>{SemanticAction::focus,
                                                  SemanticAction::press};
            return descriptor;
        }

        bool on_semantic_action(SemanticAction action,
                                std::string_view) override {
            // A row of a menu that closed takes no action.
            Impl* const impl = live();
            if (impl == nullptr) {
                return false;
            }
            (*impl).cancel_settle();
            if (action == SemanticAction::focus) {
                if (window() != nullptr) {
                    return (*window()).request_focus(shared_from_this());
                }
                return false;
            }
            if (action == SemanticAction::press &&
                item_.kind != MenuItemKind::submenu && enabled_item()) {
                (*impl).activate(depth_, index_);
                return true;
            }
            if (action == SemanticAction::expand &&
                item_.kind == MenuItemKind::submenu && enabled_item()) {
                (*impl).open_submenu(depth_, index_, true);
                return true;
            }
            if (action == SemanticAction::collapse &&
                item_.kind == MenuItemKind::submenu) {
                (*impl).remove_panels_after(depth_);
                return true;
            }
            return false;
        }

    protected:
        [[nodiscard]] bool mnemonic_matches(
            char32_t character) const noexcept override {
            return item_.kind != MenuItemKind::separator && enabled_item() &&
                   is_mnemonic(character, item_.text);
        }

        bool process_mnemonic_self(char32_t character) override {
            Impl* const impl = live();
            if (impl == nullptr || !mnemonic_matches(character)) {
                return false;
            }
            (*impl).activate(depth_, index_);
            return true;
        }

    private:
        // The row's own copy of its item, without the submenu's items (a
        // row never reads them): the snapshot goes with the close.
        [[nodiscard]] static MenuSnapshot row_item(const MenuSnapshot& item) {
            MenuSnapshot copy;
            copy.stable_id = item.stable_id;
            copy.kind = item.kind;
            copy.command = item.command;
            copy.command_state = item.command_state;
            copy.text = item.text;
            copy.italic = item.italic;
            copy.image = item.image;
            return copy;
        }

        // The open menu while this row is still the one at its depth and
        // index (a closed submenu's row is not), else null.
        [[nodiscard]] Impl* live() const noexcept {
            Impl* const impl = link_ ? (*link_).impl : nullptr;
            const bool placed = impl != nullptr && depth_ < (*impl).panels.size() &&
                                index_ < (*impl).panels[depth_].rows.size() &&
                                (*impl).panels[depth_].rows[index_].get() == this;
            return placed ? impl : nullptr;
        }

        std::shared_ptr<OpenLink> link_;
        std::size_t depth_{};
        std::size_t index_{};
        MenuSnapshot item_;
        bool enabled_item_{};
        // Whether the row mirrors, as of its last paint.
        bool mirrored_{};
        bool hot_{};
        bool focused_{};
        bool pressed_{};
    };

    void show(const Control::Ptr& invoker, Point position,
              const std::span<const MenuItemSpec> specs, const MenuOpenMode mode) {
        if (!invoker || ((*invoker).attached_window() == nullptr)) {
            throw std::logic_error("ContextMenu requires an attached owner control");
        }
        close();
        // Closing the open menu ran its handlers, which may have detached
        // the owner or destroyed its window: the menu then stays closed
        // (found by the IC fuzzer's hostile_context_menu).
        if ((*invoker).attached_window() == nullptr) {
            return;
        }
        snapshot = snapshot_items(specs);
        // Every command hidden (or nothing but separators) is a state the
        // application reaches through command visibility, and show runs
        // from pointer and key handlers: the menu stays closed rather than
        // throwing out of input handling (A-gf-controls-06-F3).
        if (snapshot.empty()) {
            return;
        }
        window = (*invoker).attached_window();
        // Every other menu on the window closes first (one menu chain per
        // window); this one is closed and not yet subscribed, so it is not
        // among them.
        (*window).announce_menu_opening();
        other_menu_opening = (*window).menu_opening().subscribe(
            owner, Delegate<>::bind<Impl, &Impl::on_other_menu_opening>(*this));
        owner_control = invoker;
        right_to_left = (*invoker).effective_layout_direction() == LayoutDirection::right_to_left;
        invoker_theme = invoker_theme_override(invoker);
        const Size client = (*window).client_size();
        // A fresh link for this open: the controls of an earlier one keep
        // theirs, which the close cleared.
        link = gui_forms::detail::make_library_shared<OpenLink>();
        (*link).impl = this;
        layer = make_control<MenuLayer>(
            StableId(std::string(owner.stable_id_) + ".overlay.layer"), *this);
        // Fresh controls without inline styles: the override cannot be refused.
        if (invoker_theme) {
            (*layer).set_theme_override(invoker_theme);
        }
        (*layer).set_requested_bounds({0.0, 0.0, client.width, client.height});
        // The layer opens first in every case: it takes outside clicks and,
        // with Popup windows, the owner's focus. The panels open in the
        // owner's warm Popup windows when the run has them (owner: menus
        // are Popups, before 0.5), else on the layer.
        overlay_token = (*window).open_overlay(invoker, layer, OverlayOptions{.transient = true});
        if (Event<>* closed = overlay_token.closed_event()) {
            overlay_revocation = (*closed).subscribe(
                owner, Delegate<>::bind<Impl, &Impl::on_overlay_revoked>(*this));
        }
        popup_mode = (*window).popup_windows_available();
        open_panel(0U, snapshot, position.x, position.y, {});
        if (panels.empty()) {
            close();
            return;
        }
        popup_mode = panels[0U].in_popup;
        Control::Ptr preferred = mode == MenuOpenMode::pointer ? panels[0U].panel : first_focusable(0U);
        if (!preferred) {
            preferred = panels[0U].panel;
        }
        // Moving the focus runs focus handlers, which may close the menu
        // or destroy it (A-gf-controls-06-F2): after each move the menu
        // goes on only if neither happened, and a scope begun for a menu
        // that closed meanwhile is ended here.
        Window& shown_in = *window;
        const std::shared_ptr<bool> gone = destroyed;
        const std::uint64_t closes = close_count;
        if (popup_mode) {
            (*layer).focusable = true;
            const FocusScopeId scope = shown_in.begin_focus_scope(layer, layer);
            if (!keep_scope(shown_in, scope, gone, closes)) {
                return;
            }
            popup_closed = shown_in.popup_window_closed().subscribe(
                owner, Delegate<std::size_t>::bind<Impl, &Impl::on_popup_closed>(*this));
            owner_active = shown_in.active_changed().subscribe(
                owner, Delegate<bool>::bind<Impl, &Impl::on_owner_active>(*this));
            owner_moved = shown_in.frame_moved().subscribe(
                owner, Delegate<>::bind<Impl, &Impl::on_owner_moved>(*this));
            static_cast<void>(focus_row(0U, preferred));
            if (*gone || close_count != closes) {
                return;
            }
        } else {
            const FocusScopeId scope = shown_in.begin_focus_scope(layer, preferred);
            if (!keep_scope(shown_in, scope, gone, closes)) {
                return;
            }
        }
        open = true;
        gui_forms::detail::call_out_last(owner.open_changed_, true);
    }

    // Keeps the focus scope show began, unless the menu was destroyed or
    // closed while the scope moved the focus: then the scope is ended (the
    // window still holds it) and show stops. False when show stops.
    bool keep_scope(Window& shown_in, FocusScopeId scope, const std::shared_ptr<bool>& gone,
                    std::uint64_t closes) noexcept {
        if (*gone || close_count != closes) {
            static_cast<void>(detail::end_focus_scope_failing_fast("context_menu.keep_scope", shown_in, scope));
            return false;
        }
        focus_scope = scope;
        return true;
    }

    void close() noexcept {
        if (closing) {
            return;
        }
        closing = true;
        ++close_count;
        if ((window != nullptr) && focus_scope) {
            static_cast<void>(detail::end_focus_scope_failing_fast("context_menu.close", *window, focus_scope));
        }
        focus_scope = {};
        hide_popups();
        other_menu_opening.disconnect();
        overlay_token.disconnect();
        overlay_revocation.disconnect();
        const bool changed = open;
        // Released when close returns, after the menu's last use here.
        const Control::Ptr invoker = reset_visual_state();
        closing = false;
        if (changed && owner.is_alive()) {
            detail::call_out_last_failing_fast("context_menu.close", owner.open_changed_, false);
        }
    }

    void on_overlay_revoked() noexcept {
        if (closing) {
            return;
        }
        if ((window != nullptr) && focus_scope) {
            static_cast<void>(detail::end_focus_scope_failing_fast("context_menu.overlay_revoked", *window, focus_scope,
                                                                   FocusScopeCloseReason::owner_unavailable));
        }
        focus_scope = {};
        overlay_revocation.disconnect();
        ++close_count;
        hide_popups();
        const bool changed = open;
        // Released when this returns, after the menu's last use here.
        const Control::Ptr invoker = reset_visual_state();
        if (changed && owner.is_alive()) {
            detail::call_out_last_failing_fast("context_menu.overlay_revoked", owner.open_changed_, false);
        }
    }

    // Whether the row at `depth` and `index` still exists and the menu has
    // not closed since `closes` was read.
    [[nodiscard]] bool row_still_shown(std::size_t depth, std::size_t index, std::uint64_t closes) const noexcept {
        const bool shown = close_count == closes && depth < panels.size() && index < panels[depth].rows.size();
        return shown;
    }

    // The owner's Popup window of a shown panel closed (the host destroyed
    // it), or the owner window stopped being active: the menu closes.
    void on_popup_closed(std::size_t slot) {
        if (slot < panels.size() && panels[slot].in_popup) {
            close();
        }
    }

    void on_owner_active(bool active) {
        if (!active) {
            close();
        }
    }

    // The owner moved under its Popup windows: they no longer sit by the
    // rows that opened them, so the whole chain closes.
    void on_owner_moved() { close(); }

    void on_other_menu_opening() { close(); }

    // Hides every Popup window the menu shows, deepest first, and empties
    // their frames.
    void hide_popups() noexcept {
        for (std::size_t depth = panels.size(); depth > 0U; --depth) {
            PanelState& state = panels[depth - 1U];
            if (!state.in_popup) {
                continue;
            }
            if (window != nullptr) {
                (*window).hide_popup_window(depth - 1U);
            }
            if (state.frame) {
                (*state.frame).release();
            }
            state.in_popup = false;
        }
        popup_closed.disconnect();
        owner_active.disconnect();
        owner_moved.disconnect();
    }

    // The window that hosts the panel at `depth`: its Popup window's model
    // while it shows there, else the owner window.
    [[nodiscard]] Window* host_of(std::size_t depth) const noexcept {
        if (depth < panels.size() && panels[depth].in_popup && (window != nullptr)) {
            Window* const model = (*window).popup_window_model(depth);
            if (model != nullptr) {
                return model;
            }
        }
        return window;
    }

    // Gives the menu's focus to `control` of the panel at `depth`, in the
    // window that hosts it; keys then go there.
    bool focus_row(std::size_t depth, const Control::Ptr& control) {
        Window* const host = host_of(depth);
        if (host == nullptr || !control) {
            return false;
        }
        focus_depth = depth;
        const bool focused = (*host).request_focus(control);
        return focused;
    }

    // A key or text event the layer received in the owner, passed to the
    // Popup whose panel has the menu's focus; false when the panels are not
    // in Popup windows.
    bool forward_key(const KeyEvent& event) {
        Window* const model = popup_mode ? host_of(focus_depth) : nullptr;
        if (model == nullptr || model == window) {
            return false;
        }
        const bool handled = (*model).dispatch_key(event);
        return handled;
    }

    bool forward_text(const TextInputEvent& event) {
        Window* const model = popup_mode ? host_of(focus_depth) : nullptr;
        if (model == nullptr || model == window) {
            return false;
        }
        const bool handled = (*model).dispatch_text(event);
        return handled;
    }

    // Shows the panel of `state` in the owner's Popup window `depth` at
    // `face` (owner client coordinates), framed with room for its shadow,
    // and starts its reveal. False when the window cannot show it.
    bool present_in_popup(std::size_t depth, PanelState& state, Rect face, bool upward) {
        // The picker slot above the menu depths is the drop-downs' (PopupLift).
        if ((window == nullptr) || depth >= frames.size() || depth >= Window::picker_popup_window_slot) {
            return false;
        }
        std::shared_ptr<PopupFrame>& frame = frames[depth];
        if (!frame) {
            frame = make_control<PopupFrame>(
                StableId(std::string(owner.stable_id_) + ".popup.frame." + std::to_string(depth)));
        }
        // The window first, so the shadow follows what it was granted.
        static_cast<void>((*window).prepare_popup_window(depth));
        (*state.panel).set_shadow((*window).popup_windows_translucent());
        const Insets outsets = (*state.panel).visual_outsets();
        (*frame).hold(state.panel, Rect{outsets.left, outsets.top, face.width, face.height});
        const Rect bounds{face.x - outsets.left, face.y - outsets.top,
                          face.width + outsets.left + outsets.right,
                          face.height + outsets.top + outsets.bottom};
        if (!(*window).show_popup_window(depth, frame, bounds)) {
            (*frame).release();
            return false;
        }
        state.frame = frame;
        state.in_popup = true;
        (*frame).reveal(upward);
        return true;
    }

    // Resets what the open menu showed and gives back the invoker, which
    // the caller releases after its last use of the menu: the invoker may
    // hold the last reference to the menu's owner (A-gf-controls-06-F1).
    [[nodiscard]] Control::Ptr reset_visual_state() noexcept {
        unlink();
        cancel_settle();
        last_pointer.reset();
        Control::Ptr invoker = std::move(owner_control);
        owner_control.reset();
        panels.clear();
        popup_mode = false;
        right_to_left = false;
        focus_depth = 0U;
        layer.reset();
        invoker_theme.reset();
        window = nullptr;
        snapshot.clear();
        open = false;
        return invoker;
    }

    // The region panels are placed in, in the owner's client coordinates:
    // in Popup mode the work area of the monitor under `at`, so menus and
    // submenus reach past the owner onto the desktop (owner, 2026-11-08:
    // Part S scope for 0.5); otherwise, or when the run cannot say the work
    // area, the owner's client area.
    [[nodiscard]] Rect placement_area(const Point at) const {
        const Size client = (*window).client_size();
        const Rect client_area{0.0, 0.0, client.width, client.height};
        if (!popup_mode) {
            return client_area;
        }
        const stxlib::Optional<Rect> work_area = (*window).popup_work_area(at);
        const Rect area = work_area.value_or(client_area);
        return area;
    }

    // The width the rows of `items` need, in logical units: the borders,
    // the gutter, the widest label and, when an item has a shortcut, the gap
    // and the widest shortcut, then the trailing chevron space. Measured
    // through the window's text engine at its text scale, as the rows draw.
    [[nodiscard]] double content_width(const std::vector<MenuSnapshot>& items) const {
        const double scale = text_scale();
        double labels = 0.0;
        double shortcuts = 0.0;
        for (const MenuSnapshot& item : items) {
            if (item.kind == MenuItemKind::separator) {
                continue;
            }
            FontSpec label_font = menu_label_font(item);
            label_font.size *= scale;
            label_font.letter_spacing *= scale;
            const std::string display_text = menu_display_text(item.text);
            const ResolvedTextLayout label = (*window).resolve_text_layout_utf8(display_text, label_font);
            labels = std::max(labels, label.logical_size.width);
            if (item.command_state.shortcut.empty()) {
                continue;
            }
            FontSpec shortcut_font = menu_shortcut_font();
            shortcut_font.size *= scale;
            shortcut_font.letter_spacing *= scale;
            const ResolvedTextLayout shortcut =
                (*window).resolve_text_layout_utf8(item.command_state.shortcut, shortcut_font);
            shortcuts = std::max(shortcuts, shortcut.logical_size.width);
        }
        // The gutters scale with the text, as the rows draw them (N111).
        const double shortcut_column = shortcuts > 0.0 ? menu_shortcut_gap * scale + shortcuts : 0.0;
        const double width = menu_border * 2.0 + 2.0 + menu_label_left * scale + labels + shortcut_column +
                             menu_trailing * scale;
        return std::ceil(width);
    }

    void open_panel(std::size_t depth, const std::vector<MenuSnapshot>& items,
                    double requested_x, double requested_y,
                    std::optional<std::size_t> parent_index) {
        if (!layer || (window == nullptr) || depth >= maximum_menu_depth) {
            return;
        }
        const std::uint64_t closes = close_count;
        remove_panels_from(depth);
        // `items` lies in the snapshot, which a close destroys.
        if (close_count != closes || panels.size() != depth) {
            return;
        }
        const Rect area = placement_area(Point{requested_x, requested_y});
        const double area_right = area.x + area.width;
        const double area_bottom = area.y + area.height;
        // As wide as its rows need (gutter, widest label, shortcut column,
        // chevron), at least the menu's preferred width, at most the area.
        const double wanted_width = std::max(owner.preferred_width.read() * text_scale(), content_width(items));
        const double panel_width = std::max(0.0, std::min(wanted_width, area.width - 8.0));
        double content = menu_border * 2.0;
        for (const MenuSnapshot& item : items) {
            content += row_height(item, text_scale());
        }
        const double maximum_height = std::max(command_row_height + menu_border * 2.0,
                                                area.height - 8.0);
        const double viewport = std::min(content, maximum_height);
        // A right-to-left root panel hangs left from its point: the point is
        // its right edge (WinForms' RightToLeft context menus).
        const double wanted_x = right_to_left && depth == 0U ? requested_x - panel_width : requested_x;
        const double x = std::clamp(wanted_x, area.x + 4.0,
                                    std::max(area.x + 4.0, area_right - panel_width - 4.0));
        // A root panel overrunning the area's bottom flips above the point
        // when it fits there; a submenu, or a root panel fitting neither
        // way, moves up to fit.
        const bool overruns = requested_y + viewport > area_bottom - 4.0;
        const bool flips = overruns && depth == 0U && requested_y - viewport >= area.y + 4.0;
        const double placed_y = flips ? requested_y - viewport : requested_y;
        const double y = std::clamp(placed_y, area.y + 4.0,
                                    std::max(area.y + 4.0, area_bottom - viewport - 4.0));
        PanelState state;
        state.items = &items;
        state.parent_index = parent_index;
        state.content_height = content;
        state.viewport_height = viewport;
        state.width = panel_width;
        state.panel = make_control<MenuPanel>(
            StableId(std::string(owner.stable_id_) + ".overlay.panel." + std::to_string(depth)),
            *this, depth);
        (*state.panel).set_requested_bounds({x, y, panel_width, viewport});
        // A panel in a Popup window is not under the layer: it carries the
        // invoker's theme itself.
        if (invoker_theme) {
            (*state.panel).set_theme_override(invoker_theme);
        }
        state.face = Rect{x, y, panel_width, viewport};
        state.rows.reserve(items.size());
        for (std::size_t index = 0; index < items.size(); ++index) {
            std::shared_ptr<gui_forms::ContextMenu::Impl::MenuRow> row = make_control<MenuRow>(
                StableId(std::string(owner.stable_id_) + ".overlay.row." + items[index].stable_id),
                *this, depth, index, items[index]);
            (*state.panel).add_child(row);
            state.rows.push_back(std::move(row));
        }
        const Rect face = state.face;
        panels.push_back(std::move(state));
        PanelState& placed = panels.back();
        layout_rows(depth);
        // A panel clamped above where it was asked for opens upward.
        const bool upward = y < requested_y;
        const bool presented = popup_mode && present_in_popup(depth, placed, face, upward);
        // Showing the Popup window may have closed the menu, destroying
        // `placed`.
        if (close_count != closes || panels.size() != depth + 1U) {
            return;
        }
        if (!presented) {
            // Placed against the work area but refused a Popup (the host
            // refused, or the depth is past the menu slots): back inside
            // the owner's client, where the layer shows it.
            if (popup_mode) {
                const Size client = (*window).client_size();
                const double inside_x = std::clamp(face.x, 4.0, std::max(4.0, client.width - face.width - 4.0));
                const double inside_y = std::clamp(face.y, 4.0, std::max(4.0, client.height - face.height - 4.0));
                const Rect inside{inside_x, inside_y, face.width, face.height};
                placed.face = inside;
                (*placed.panel).set_requested_bounds(inside);
            }
            (*placed.panel).set_shadow(true);
            (*layer).add_child(placed.panel);
        }
    }

    void layout_rows(std::size_t depth) {
        if (depth >= panels.size()) {
            return;
        }
        PanelState& state = panels[depth];
        double y = menu_border - state.scroll_offset;
        for (std::size_t index = 0; index < state.rows.size(); ++index) {
            const double height = row_height((*state.items)[index], text_scale());
            (*state.rows[index]).set_requested_bounds(
                {menu_border, y,
                 std::max(0.0, state.width - menu_border * 2.0), height});
            (*state.rows[index]).visible = y + height > menu_border && y < state.viewport_height - menu_border;
            y += height;
        }
    }

    void remove_panels_from(std::size_t depth) {
        // A row the pointer rests on in a panel that goes would name a row
        // of whatever panel shows at that depth next.
        if (settle_target && (*settle_target).depth >= depth) {
            cancel_settle();
        }
        while (panels.size() > depth) {
            // Out of the list first: hiding the window may run code that
            // reads the panels (or closes the menu and empties them).
            const std::size_t slot = panels.size() - 1U;
            PanelState removed = std::move(panels.back());
            panels.pop_back();
            if (removed.in_popup) {
                if (window != nullptr) {
                    (*window).hide_popup_window(slot);
                }
                if (removed.frame) {
                    (*removed.frame).release();
                }
            }
            const std::shared_ptr<MenuPanel>& panel = removed.panel;
            if (layer && panel && (*panel).parent().get() == layer.get()) {
                static_cast<void>((*layer).remove_child((*panel).runtime_id()));
            }
        }
        if (depth > 0U && depth - 1U < panels.size()) {
            const std::optional<std::size_t> source = panels[depth - 1U].child_source_index;
            panels[depth - 1U].child_source_index.reset();
            if (source && *source < panels[depth - 1U].rows.size()) {
                (*panels[depth - 1U].rows[*source]).submenu_changed();
            }
        }
    }

    void remove_panels_after(std::size_t depth) {
        remove_panels_from(depth + 1U);
    }

    [[nodiscard]] Control::Ptr first_focusable(std::size_t depth) const {
        if (depth >= panels.size()) {
            return {};
        }
        for (const std::shared_ptr<gui_forms::ContextMenu::Impl::MenuRow>& row : panels[depth].rows) {
            if ((*row).focusable.read() && (*row).effectively_visible()) {
                return row;
            }
        }
        for (const std::shared_ptr<gui_forms::ContextMenu::Impl::MenuRow>& row : panels[depth].rows) {
            if ((*row).focusable.read()) {
                return row;
            }
        }
        return {};
    }

    void ensure_visible(std::size_t depth, std::size_t index) {
        if (depth >= panels.size() || index >= panels[depth].rows.size()) {
            return;
        }
        PanelState& state = panels[depth];
        double top = menu_border;
        for (std::size_t current = 0; current < index; ++current) {
            top += row_height((*state.items)[current], text_scale());
        }
        const double bottom = top + row_height((*state.items)[index], text_scale());
        const double visible_top = state.scroll_offset + menu_border;
        const double visible_bottom = state.scroll_offset + state.viewport_height - menu_border;
        if (top < visible_top) {
            state.scroll_offset = std::max(0.0, top - menu_border);
        } else if (bottom > visible_bottom) {
            state.scroll_offset = std::min(
                std::max(0.0, state.content_height - state.viewport_height),
                bottom - state.viewport_height + menu_border);
        }
        layout_rows(depth);
    }

    void scroll(std::size_t depth, std::int32_t rows) {
        if (depth >= panels.size()) {
            return;
        }
        PanelState& state = panels[depth];
        const double maximum = std::max(0.0,
            state.content_height - state.viewport_height);
        const double next = std::clamp(
            state.scroll_offset + static_cast<double>(rows) * command_row_height *
                text_scale(),
            0.0, maximum);
        if (next == state.scroll_offset) {
            return;
        }
        state.scroll_offset = next;
        layout_rows(depth);
    }

    // The row at `depth` and `index` becomes the panel's hot row and takes
    // the menu's focus. False when the menu closed meanwhile (a focus
    // handler may close it) or the row is gone.
    bool mark_hot(std::size_t depth, std::size_t index) {
        if (depth >= panels.size() || index >= panels[depth].rows.size()) {
            return false;
        }
        for (std::size_t current = 0; current < panels[depth].rows.size(); ++current) {
            (*panels[depth].rows[current]).set_hot(current == index);
        }
        const std::uint64_t closes = close_count;
        if ((window != nullptr) && (*panels[depth].rows[index]).focusable.read()) {
            static_cast<void>(focus_row(depth, panels[depth].rows[index]));
        }
        const bool shown = row_still_shown(depth, index, closes);
        return shown;
    }

    // Whether `item` is an inert row: one that takes no input (a separator,
    // a disabled command or submenu), as MenuRow's enabled says. It never
    // turns hot; resting on it only closes another row's submenu.
    [[nodiscard]] static bool inert_item(const MenuSnapshot& item) noexcept {
        const bool inert = item.kind == MenuItemKind::separator || !snapshot_enabled(item);
        return inert;
    }

    // The inert row of the panel at `depth` under `window_position` (in the
    // window that hosts the panel), if any.
    [[nodiscard]] std::optional<std::size_t> inert_row_at(std::size_t depth, const Point window_position) const {
        std::optional<std::size_t> found;
        if (depth >= panels.size() || panels[depth].items == nullptr) {
            return found;
        }
        const std::vector<std::shared_ptr<MenuRow>>& rows = panels[depth].rows;
        for (std::size_t index = 0U; index < rows.size() && index < (*panels[depth].items).size(); ++index) {
            const bool inert = inert_item((*panels[depth].items)[index]);
            if (inert && (*rows[index]).absolute_bounds().contains(window_position)) {
                found = index;
                break;
            }
        }
        return found;
    }

    // The pointer is on the row at `depth` and `index` now (a press, or a
    // rest that outlasted the menu show delay): the row turns hot, its
    // submenu opens, and a submenu of another row of the panel closes.
    void hover(std::size_t depth, std::size_t index) {
        cancel_settle();
        if (depth >= panels.size() || index >= panels[depth].rows.size()) {
            return;
        }
        // An inert row never turns hot; resting on it only closes the
        // submenu of another row.
        if (inert_item((*panels[depth].items)[index])) {
            remove_panels_after(depth);
            return;
        }
        if (!mark_hot(depth, index)) {
            return;
        }
        const MenuSnapshot& item = (*panels[depth].items)[index];
        if (item.kind == MenuItemKind::submenu) {
            open_submenu(depth, index, false);
        } else {
            remove_panels_after(depth);
        }
    }

    // -- Submenus opening and closing by themselves -------------------------
    //
    // A pointer move over a row turns the row hot at once; what the row
    // does to submenus waits for the pointer to rest there for the menu
    // show delay (PointerSettings::menu_show_milliseconds, 300 ms on every
    // host unless the program sets another; menu_utilities.hpp):
    // a submenu row opens its submenu, and any row closes the submenu
    // another row of its panel opened. Event order: each move either
    // cancels the wait (the pointer is back on the open submenu's row, or
    // has reached the submenu) or (re)starts it for the row it is on; the
    // settle timer then calls hover for that row, on the UI thread, unless
    // the menu closed or the row's panel went in between (close_count and
    // remove_panels_from). A move heading from the open submenu's row for
    // the submenu, across other rows of the panel (the safe triangle: the
    // move ends inside the triangle from where it began to the submenu
    // face's near corners), leaves the rows as they are and restarts the
    // wait from the row it ends on; resting there settles on that row. A
    // pointer leaving every panel leaves the submenus as they are, as
    // Windows, macOS and GTK menus do.

    // The row the pointer rests on, waiting for the delay.
    struct SettleTarget final {
        std::size_t depth{};
        std::size_t index{};
    };

    // Where a pointer move over a row ended, in the owner's client
    // coordinates, and the depth of the row's panel.
    struct PointerSample final {
        Point at{};
        std::size_t depth{};
    };

    // The settle timer's target: the menu, its destruction mark (the timer
    // is revoked with the menu, but a poll already running may still call),
    // and the close count when the wait began.
    struct SettleElapsed final {
        Impl* impl{};
        std::shared_ptr<bool> gone;
        std::uint64_t closes{};

        void operator()(FrameTime) const {
            if (*gone) {
                return;
            }
            (*impl).settle_elapsed(closes);
        }
    };

    // The menu show delay the owner window reports now.
    [[nodiscard]] std::chrono::milliseconds menu_show_delay() const noexcept {
        if (window == nullptr) {
            return std::chrono::milliseconds(0);
        }
        const std::uint32_t delay = (*window).presentation_settings().pointer.menu_show_milliseconds;
        return std::chrono::milliseconds(delay);
    }

    // A point in the window that hosts the panel at `depth`, in the owner's
    // client coordinates, where the panels' faces are: the panel's face
    // plus the point's offset within the panel, wherever the panel shows.
    [[nodiscard]] Point owner_point(std::size_t depth, const Point window_position) const {
        const Rect face = panels[depth].face;
        const Rect panel_bounds = (*panels[depth].panel).absolute_bounds();
        const Point point{face.x + (window_position.x - panel_bounds.x), face.y + (window_position.y - panel_bounds.y)};
        return point;
    }

    // Whether a move from `from` to `to` (owner client coordinates) heads
    // for the submenu open from the panel at `depth`: `to` lies in the
    // triangle from `from` to the two corners of the submenu face's edge
    // nearer the parent (its left edge when it opened rightward, else its
    // right edge).
    [[nodiscard]] bool aiming_at_submenu(std::size_t depth, const Point from, const Point to) const noexcept {
        const bool aiming = aiming_at_submenu_face(panels[depth].face, panels[depth + 1U].face, from, to);
        return aiming;
    }

    void cancel_settle() noexcept {
        settle_timer.disconnect();
        settle_target.reset();
    }

    // Waits `delay` for the pointer to rest on the row at `depth` and
    // `index`, replacing any earlier wait.
    void schedule_settle(std::size_t depth, std::size_t index, const std::chrono::milliseconds delay) {
        cancel_settle();
        settle_target = SettleTarget{depth, index};
        settle_timer = (*window).schedule_ui_timer(owner, menu_settle_interval, FrameClock::now() + delay,
                                                   SettleElapsed{this, destroyed, close_count});
    }

    void settle_elapsed(std::uint64_t closes) {
        if (closes != close_count || !settle_target) {
            return;
        }
        const SettleTarget target = *settle_target;
        cancel_settle();
        hover(target.depth, target.index);
    }

    // A pointer move over the row at `depth` and `index`, at
    // `window_position` in the window that hosts the row's panel.
    void pointer_moved(std::size_t depth, std::size_t index, const Point window_position) {
        if (depth >= panels.size() || index >= panels[depth].rows.size() || window == nullptr) {
            return;
        }
        const Point at = owner_point(depth, window_position);
        const std::optional<PointerSample> from = last_pointer;
        last_pointer = PointerSample{at, depth};
        ++pointer_moves;
        // In a panel deeper than the row waited on: the pointer reached the
        // submenu, which stays.
        if (settle_target && (*settle_target).depth < depth) {
            cancel_settle();
        }
        const std::optional<std::size_t> source = panels[depth].child_source_index;
        const bool submenu_shown = source.has_value() && panels.size() > depth + 1U;
        const bool on_source = submenu_shown && *source == index;
        const std::chrono::milliseconds delay = menu_show_delay();
        // Aiming is judged only from a move that began in the same panel.
        const bool same_panel = from.has_value() && (*from).depth == depth;
        if (submenu_shown && !on_source && same_panel && aiming_at_submenu(depth, (*from).at, at)) {
            schedule_settle(depth, index, std::max(delay, minimum_aim_rest));
            return;
        }
        if (on_source) {
            cancel_settle();
            static_cast<void>(mark_hot(depth, index));
            return;
        }
        const bool waiting_here = settle_target && (*settle_target).depth == depth && (*settle_target).index == index;
        const MenuSnapshot& item = (*panels[depth].items)[index];
        const bool inert = inert_item(item);
        if (!inert && !mark_hot(depth, index)) {
            return;
        }
        const bool opens = item.kind == MenuItemKind::submenu && !item.children.empty() && snapshot_enabled(item);
        if (!opens && !submenu_shown) {
            cancel_settle();
            return;
        }
        if (delay.count() == 0) {
            cancel_settle();
            hover(depth, index);
            return;
        }
        // The wait runs from the move that entered the row.
        if (waiting_here) {
            return;
        }
        schedule_settle(depth, index, delay);
    }

    void open_submenu(std::size_t depth, std::size_t index, bool focus_first) {
        if (depth >= panels.size() || index >= panels[depth].rows.size()) {
            return;
        }
        const MenuSnapshot& item = (*panels[depth].items)[index];
        if (item.kind != MenuItemKind::submenu || item.children.empty() ||
            !snapshot_enabled(item)) {
            return;
        }
        if (panels[depth].child_source_index != index ||
            panels.size() <= depth + 1U) {
            // In the owner's client coordinates: the parent's face, and the
            // row's offset within its panel wherever the panel shows.
            const Rect parent = panels[depth].face;
            const Rect panel_bounds = (*panels[depth].panel).absolute_bounds();
            const Rect row_bounds = (*panels[depth].rows[index]).absolute_bounds();
            const Rect row{parent.x, parent.y + (row_bounds.y - panel_bounds.y), parent.width, row_bounds.height};
            const double right_x = parent.x + parent.width - 3.0;
            const Rect area = placement_area(Point{right_x, row.y});
            const double wanted_width =
                std::max(owner.preferred_width.read() * text_scale(), content_width(item.children));
            const double child_width = std::max(0.0, std::min(wanted_width, area.width - 8.0));
            // Past the area's right edge the submenu flips to the left; a
            // right-to-left menu opens it to the left and flips it right
            // past the area's left edge.
            const double left_x = parent.x - child_width + 3.0;
            double x = right_x;
            if (right_to_left) {
                const bool flips = left_x - 4.0 < area.x;
                x = flips ? right_x : left_x;
            } else {
                const bool flips = right_x + child_width + 4.0 > area.x + area.width;
                x = flips ? left_x : right_x;
            }
            // The row whose submenu this one replaces: open_panel removes that
            // submenu after the index below names the new row, so
            // remove_panels_from cannot tell the old row, and it would keep
            // its open plate and expanded state.
            const std::optional<std::size_t> replaced = panels[depth].child_source_index;
            panels[depth].child_source_index = index;
            const std::uint64_t closes = close_count;
            // Its first row level with the row that opened it.
            open_panel(depth + 1U, item.children, x, row.y - menu_border, index);
            if (!row_still_shown(depth, index, closes)) {
                return;
            }
            panels[depth].child_source_index = index;
            if (replaced && *replaced != index && *replaced < panels[depth].rows.size()) {
                (*panels[depth].rows[*replaced]).submenu_changed();
            }
            (*panels[depth].rows[index]).submenu_changed();
        }
        if (focus_first && (window != nullptr)) {
            if (const Control::Ptr first = first_focusable(depth + 1U)) {
                static_cast<void>(focus_row(depth + 1U, first));
            }
        }
    }

    void close_submenu(std::size_t depth) {
        if (depth == 0U) {
            if (navigate_root(-1)) {
                return;
            }
            close();
            return;
        }
        const std::optional<std::size_t> parent = panels[depth].parent_index;
        remove_panels_from(depth);
        if ((window != nullptr) && parent && depth - 1U < panels.size() &&
            *parent < panels[depth - 1U].rows.size()) {
            static_cast<void>(focus_row(depth - 1U, panels[depth - 1U].rows[*parent]));
        }
    }

    void move_focus(std::size_t depth, std::size_t index, std::int32_t direction) {
        if (depth >= panels.size() || panels[depth].rows.empty()) {
            return;
        }
        const std::size_t count = panels[depth].rows.size();
        for (std::size_t step = 1U; step <= count; ++step) {
            const std::ptrdiff_t raw = static_cast<std::ptrdiff_t>(index) +
                static_cast<std::ptrdiff_t>(direction) *
                    static_cast<std::ptrdiff_t>(step);
            const std::size_t candidate = static_cast<std::size_t>(
                (raw % static_cast<std::ptrdiff_t>(count) +
                 static_cast<std::ptrdiff_t>(count)) %
                static_cast<std::ptrdiff_t>(count));
            if ((*panels[depth].rows[candidate]).focusable.read()) {
                ensure_visible(depth, candidate);
                if (window != nullptr) {
                    static_cast<void>(focus_row(depth, panels[depth].rows[candidate]));
                }
                return;
            }
        }
    }

    void focus_edge(std::size_t depth, bool last) {
        if (depth >= panels.size()) {
            return;
        }
        std::vector<std::shared_ptr<MenuRow>>& rows = panels[depth].rows;
        if (last) {
            for (std::size_t index = rows.size(); index > 0U; --index) {
                if ((*rows[index - 1U]).focusable.read()) {
                    ensure_visible(depth, index - 1U);
                    if (window != nullptr) {
                        static_cast<void>(focus_row(depth, rows[index - 1U]));
                    }
                    return;
                }
            }
        } else {
            for (std::size_t index = 0U; index < rows.size(); ++index) {
                if ((*rows[index]).focusable.read()) {
                    ensure_visible(depth, index);
                    if (window != nullptr) {
                        static_cast<void>(focus_row(depth, rows[index]));
                    }
                    return;
                }
            }
        }
    }

    void activate(std::size_t depth, std::size_t index) {
        if (depth >= panels.size() || index >= panels[depth].rows.size()) {
            return;
        }
        const MenuSnapshot& item = (*panels[depth].items)[index];
        if (item.kind == MenuItemKind::submenu) {
            open_submenu(depth, index, true);
            return;
        }
        if (item.kind == MenuItemKind::separator || !item.command_state.enabled) {
            return;
        }
        const std::string source_id = std::string(
            (*panels[depth].rows[index]).stable_id().value());
        const std::string item_id = item.stable_id;
        // An item without a Command (GAPS E9) is chosen with an empty
        // command_id; there is nothing to execute.
        const std::shared_ptr<Command> command = item.command;
        // The command and the item_invoked handlers may destroy the menu
        // (a command that removes and drops the menu's owner): the invoker
        // is held for the call, and after each the menu goes on only if it
        // was not destroyed (A-gf-controls-06-F1).
        const std::shared_ptr<bool> gone = destroyed;
        const Control::Ptr invoker = owner_control;
        const std::string command_id = command ? std::string((*command).stable_id()) : std::string{};
        // Release containment and restore the invoker before application code
        // runs. A command may deliberately focus its resulting surface; doing
        // this after execution would overwrite that destination with the menu
        // invoker during overlay teardown.
        if ((window != nullptr) && focus_scope) {
            static_cast<void>((*window).end_focus_scope(focus_scope));
        }
        focus_scope = {};
        bool executed = !command;
        if (command && window != nullptr) {
            executed = (*command).execute_routed(*window, source_id);
        } else if (command) {
            executed = (*command).execute(source_id);
        }
        if (*gone) {
            return;
        }
        if (executed && owner.is_alive()) {
            MenuItemInvocation invocation{to_public(owner.stable_id_), item_id,
                                          command_id, source_id};
            // The menu owns this state: its survival is this state's.
            if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(owner),
                                             owner.item_invoked_, invocation)) {
                return;
            }
        }
        if (*gone) {
            return;
        }
        close();
    }

    // A typed character in the panel at depth. One enabled item whose
    // mnemonic matches is activated (a submenu opens); several take the
    // focus in turn, starting after the focused row. When no mnemonic
    // matches, the items without a mnemonic whose text starts with the
    // character are taken the same way (the first-letter jump of Windows
    // menus and ToolStripDropDown). Returns false when nothing matches.
    bool type_mnemonic(std::size_t depth, std::optional<std::size_t> focused,
                       char32_t character) {
        if (depth >= panels.size() || (panels[depth].items == nullptr)) {
            return false;
        }
        const PanelState& state = panels[depth];
        const std::size_t count = std::min((*state.items).size(), state.rows.size());
        std::vector<std::size_t> matches;
        for (std::size_t index = 0U; index < count; ++index) {
            const MenuSnapshot& item = (*state.items)[index];
            if (item.kind != MenuItemKind::separator && snapshot_enabled(item) &&
                is_mnemonic(character, item.text)) {
                matches.push_back(index);
            }
        }
        if (matches.empty()) {
            for (std::size_t index = 0U; index < count; ++index) {
                const MenuSnapshot& item = (*state.items)[index];
                if (item.kind != MenuItemKind::separator && snapshot_enabled(item) &&
                    is_first_letter(character, item.text)) {
                    matches.push_back(index);
                }
            }
        }
        if (matches.empty()) {
            return false;
        }
        if (matches.size() == 1U) {
            activate(depth, matches.front());
            return true;
        }
        std::size_t next = matches.front();
        if (focused) {
            for (const std::size_t index : matches) {
                if (index > *focused) {
                    next = index;
                    break;
                }
            }
        }
        ensure_visible(depth, next);
        if (window != nullptr) {
            static_cast<void>(focus_row(depth, panels[depth].rows[next]));
        }
        return true;
    }

    [[nodiscard]] bool submenu_open(std::size_t depth,
                                    std::size_t index) const noexcept {
        return depth < panels.size() &&
               panels[depth].child_source_index == index &&
               panels.size() > depth + 1U;
    }

    [[nodiscard]] bool navigate_root(std::int32_t direction) {
        return root_navigation_handler &&
               detail::call_out_last_relaying("context_menu.root_navigation", root_navigation_handler, direction);
    }

    ContextMenu& owner;
    Window* window{};
    Control::Ptr owner_control;
    // The invoker's nearest theme override while open (none: the window's).
    std::shared_ptr<const Theme> invoker_theme;
    std::shared_ptr<MenuLayer> layer;
    // The open menu's link (see OpenLink), null while closed.
    std::shared_ptr<OpenLink> link;
    std::vector<MenuSnapshot> snapshot;
    std::vector<PanelState> panels;
    OverlayToken overlay_token;
    SubscriptionToken overlay_revocation;
    FocusScopeId focus_scope{};
    // The panels show in the owner's Popup windows (decided per show).
    bool popup_mode{};
    // The invoker resolved right to left when the menu opened (decided per
    // show): rows mirror, submenus open leftward and Left/Right swap.
    bool right_to_left{};
    // The depth of the panel holding the menu's focus.
    std::size_t focus_depth{};
    // The Popup frames, made on first use and kept (warm) per depth.
    std::array<std::shared_ptr<PopupFrame>, maximum_menu_depth> frames{};
    SubscriptionToken popup_closed;
    SubscriptionToken owner_active;
    SubscriptionToken owner_moved;
    // The row the pointer rests on and the timer that settles on it when the
    // menu show delay elapses; none, and disconnected, while nothing waits.
    std::optional<SettleTarget> settle_target;
    FrameRequestToken settle_timer;
    // The pointer's last move over a row; none until the first move of
    // each opening.
    std::optional<PointerSample> last_pointer;
    // Counts pointer moves over the menu's rows, every opening together:
    // a surface that opened the menu as its submenu (the ribbon's two-pane
    // application menu) compares it across its own rest to tell that the
    // pointer reached the submenu meanwhile (pointer_moves_over_rows).
    std::uint64_t pointer_moves{};
    // The window's menu_opening, while the menu shows (both modes).
    SubscriptionToken other_menu_opening;
    bool open{};
    bool closing{};
    // Counts closes. Showing a Popup window, focusing a row or hiding a
    // window can run code that closes the menu (an owner deactivated, a
    // focus handler, a host that closed a slot); a caller that held a depth
    // and an index across such a call compares this counter before it uses
    // them again, since close() destroys every panel, row and the snapshot
    // the rows refer to (owner, 2026-11-10: the use after free in
    // open_submenu, gdb2 to gdb4).
    std::uint64_t close_count{};
    // Set when the menu is destroyed. A call that runs application code
    // (a command, a focus or item_invoked handler) holds a copy and stops
    // when it is set, since the code may have destroyed the menu with its
    // owner (A-gf-controls-06-F1). Allocated with the menu: a menu that
    // cannot allocate it is not made.
    std::shared_ptr<bool> destroyed = gui_forms::detail::make_library_shared<bool>(false);
    std::function<bool(std::int32_t)> root_navigation_handler;
    std::function<bool(const PointerEvent&)> outside_pointer_handler;
};

ContextMenu::ContextMenu(std::string stable_id)
    : stable_id_(std::move(stable_id)), impl_(std::make_unique<Impl>(*this)) {
    if (!valid_stable_id(stable_id_)) {
        throw std::invalid_argument(
            "ContextMenu identity must be '.'-separated segments of lowercase ASCII letters and digits "
            "joined by single '-'");
    }
}

ContextMenu::~ContextMenu() {
    close();
}

void ContextMenu::set_items(std::vector<MenuItemSpec> items) {
    if (!is_alive()) {
        throw std::logic_error("disposed ContextMenu cannot change items");
    }
    std::unordered_set<std::string> identities;
    std::size_t count{};
    validate_specs(items, identities, 1U, count);
    close();
    items_ = to_library(std::move(items));
}

// A changed width closes an open menu first.
void ContextMenu::prepare_write(const decltype(preferred_width)&, double& incoming) {
    if (!is_alive()) {
        throw std::logic_error(
            "disposed ContextMenu cannot change preferred width");
    }
    if (!ic::admits_preferred_width(incoming)) {
        throw std::invalid_argument(
            "ContextMenu preferred width must be finite and between 120 and 1024");
    }
    if (same_value(preferred_width.read(), incoming)) {
        return;
    }
    close();
}

void ContextMenu::written(const decltype(preferred_width)&) {}

void ContextMenu::show(const Control::Ptr& owner, const Point window_position, const MenuOpenMode mode) {
    if (!is_alive()) {
        throw std::logic_error("disposed ContextMenu cannot open");
    }
    if (mode != MenuOpenMode::keyboard && mode != MenuOpenMode::pointer) {
        throw std::invalid_argument("ContextMenu opening mode is invalid");
    }
    if (!std::isfinite(window_position.x) || !std::isfinite(window_position.y)) {
        throw std::invalid_argument("ContextMenu position must be finite");
    }
    (*impl_).show(owner, window_position, items_, mode);
}

void ContextMenu::close() noexcept {
    if (impl_) {
        (*impl_).close();
    }
}

bool ContextMenu::is_open() const noexcept {
    return impl_ && (*impl_).open;
}

void ContextMenu::set_root_navigation_handler(
    std::function<bool(std::int32_t)> handler) {
    (*impl_).root_navigation_handler = std::move(handler);
}

void ContextMenu::set_outside_pointer_handler(
    std::function<bool(const PointerEvent&)> handler) {
    (*impl_).outside_pointer_handler = std::move(handler);
}

std::uint64_t ContextMenu::pointer_moves_over_rows() const noexcept {
    const std::uint64_t moves = impl_ ? (*impl_).pointer_moves : 0U;
    return moves;
}

stxlib::Optional<Rect> ContextMenu::panel_face(const std::size_t depth) const noexcept {
    stxlib::Optional<Rect> face{};
    if (!impl_ || !(*impl_).open || depth >= (*impl_).panels.size()) {
        return face;
    }
    face.set((*impl_).panels[depth].face);
    return face;
}

void ContextMenu::on_dispose() noexcept {
    close();
}

namespace {

// The events ContextMenu adds to those of Component, in declaration order.
constexpr stx::Array<InteractionDeclaration, 2> context_menu_interactions{{
    {.name = "item_invoked", .payload = "MenuItemInvocation", .mutable_payload = false},
    {.name = "open_changed", .payload = "bool", .mutable_payload = false},
}};

} // namespace

void ContextMenu::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Component::append_interactions(interactions);
    interactions.insert(interactions.end(), context_menu_interactions.begin(), context_menu_interactions.end());
}

// property_codemod begin ContextMenu (tools/property_families/context_menu.json; generated, do not edit)

// property_codemod end ContextMenu

} // namespace gui_forms
