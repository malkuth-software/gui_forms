#include "../../core/binding/property_table/local_entries.hpp"
#include "../../core/collections/array.hpp"
#include "../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/button_base.hpp"
#include "gui_forms/binding/property_spec/property_spec.hpp"
#include "../../core/failure/fail_fast.hpp"
#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/controls/button.hpp"
#include "gui_forms/controls/check_box.hpp"
#include "gui_forms/commands.hpp"
#include "gui_forms/connected_controls.hpp"
#include "../basic/basic_control_rendering.hpp"
#include "choice_indicator_property.hpp"
#include "gui_forms/detail/bound_member_function.hpp"
#include "gui_forms/detail/property_binding_adapters.hpp"
#include "gui_forms/resources/stock_icons/stock_icons.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "button_base_ic_checks.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <typeinfo>
#include <stdexcept>
#include <utility>
#include <vector>

namespace gui_forms {
namespace ic = detail::ic::button_base;

namespace {

constexpr stx::Array<PropertyEnumChoiceSpec, 4U> choice_indicator_style_enum_choices{{
    {"classic", 0}, {"modern", 1}, {"toggle", 2}, {"lamp", 3},
}};
constexpr PropertyEnumerationSpec choice_indicator_style_enum_spec{
    "indicator_style", choice_indicator_style_enum_choices, false};

} // namespace

std::shared_ptr<const PropertyEnumDescriptor> button_base_detail::choice_indicator_style_enum() {
    std::shared_ptr<const PropertyEnumDescriptor> held = property_enumeration<choice_indicator_style_enum_spec>();
    return held;
}

class ButtonBase::CommandConnection final
    : public std::enable_shared_from_this<CommandConnection> {
public:
    CommandConnection(ButtonBase& button, Command& command)
        : button_(button), command_(command) {
        if (!command.is_alive()) {
            throw std::invalid_argument("cannot bind a disposed Command");
        }
        const Delegate<const CommandState&> changed =
            Delegate<const CommandState&>::bind<CommandConnection,
                &CommandConnection::apply>(*this);
        state_ = command.state_changed().subscribe(button, changed);
        const Delegate<ButtonBase&> clicked = Delegate<ButtonBase&>::bind<
            CommandConnection, &CommandConnection::invoke>(*this);
        click_ = button.clicked().subscribe(button, clicked);
        CheckBox* const check_box = dynamic_cast<CheckBox*>(&button);
        if (check_box != nullptr) {
            const Delegate<bool> checked = Delegate<bool>::bind<
                CommandConnection, &CommandConnection::publish_checked>(*this);
            checked_ = (*check_box).checked_changed().subscribe(button, checked);
        }
    }

    [[nodiscard]] bool connected() const noexcept {
        const bool connected = state_.connected();
        return connected;
    }
    void synchronize() { apply(command_.state()); }
    void disconnect() noexcept {
        state_.disconnect();
        click_.disconnect();
        checked_.disconnect();
    }

private:
    void apply(const CommandState& state) {
        const std::shared_ptr<CommandConnection> connection = shared_from_this();
        const Control::Ptr retained = button_.weak_from_this().lock();
        const bool enabled = state.enabled;
        const bool checked = state.checked;
        const bool checkable = state.checkable;
        const std::uint64_t generation = state.generation;
        ButtonBase& button = button_;
        button.enabled = enabled;
        // set_enabled may remove this connection; use only the retained control.
        if (!button.is_alive() || !state_.connected()) {
            return;
        }
        if (command_.state().generation != generation) {
            return;
        }
        CheckBox* const check_box = dynamic_cast<CheckBox*>(&button);
        if (check_box != nullptr && checkable) {
            if ((*check_box).checked.read() != checked) {
                (*check_box).checked = checked;
            }
            return;
        }
        Button* const push_button = dynamic_cast<Button*>(&button);
        if (push_button != nullptr) {
            (*push_button).selected = checkable && checked;
        }
    }
    void publish_checked(const bool checked) {
        if (!state_.connected()) {
            return;
        }
        command_.set_checked(checked);
    }
    // Through the window's command chain when the button has a window
    // (owner decision DK-47); a detached button executes the command.
    void invoke(ButtonBase& source) {
        if (!state_.connected()) {
            return;
        }
        Window* const window = source.attached_window();
        if (window != nullptr) {
            static_cast<void>(command_.execute_routed(*window, source.stable_id().value()));
            return;
        }
        static_cast<void>(command_.execute(source.stable_id().value()));
    }
    ButtonBase& button_;
    Command& command_;
    SubscriptionToken state_{};
    SubscriptionToken click_{};
    SubscriptionToken checked_{};
};

ButtonBase::~ButtonBase() = default;

void ButtonBase::bind(Command& command) {
    require_mutable();
    const Control::Ptr retained = weak_from_this().lock();
    std::shared_ptr<CommandConnection> connection =
        gui_forms::detail::make_library_shared<CommandConnection>(*this, command);
    unbind_command();
    command_connection_ = std::move(connection);
    (*command_connection_).synchronize();
}

bool ButtonBase::command_connected() const noexcept {
    const bool connected = command_connection_ && (*command_connection_).connected();
    return connected;
}

void ButtonBase::unbind_command() noexcept {
    if (command_connection_) {
        (*command_connection_).disconnect();
    }
    command_connection_.reset();
}

namespace {

// aligned_rect for a button's text block: a block taller than the content
// box keeps its own height and overflows by its alignment (centred for a
// middle row), instead of being pinned to the content's top, which put the
// baseline on or below the bottom edge of a short button (sweep defect D6).
[[nodiscard]] Rect aligned_text_block(Rect content, Size size, ContentAlignment alignment) noexcept {
    Rect placed = aligned_rect(content, size, alignment);
    if (!(size.height > content.height)) {
        return placed;
    }
    double share = 0.5;
    switch (alignment) {
    case ContentAlignment::top_left:
    case ContentAlignment::top_center:
    case ContentAlignment::top_right:
        share = 0.0;
        break;
    case ContentAlignment::middle_left:
    case ContentAlignment::middle_center:
    case ContentAlignment::middle_right:
        share = 0.5;
        break;
    case ContentAlignment::bottom_left:
    case ContentAlignment::bottom_center:
    case ContentAlignment::bottom_right:
        share = 1.0;
        break;
    default:
        // ContentAlignment names only the nine values above; a value outside
        // them centres the block like the middle row.
        share = 0.5;
        break;
    }
    placed.y = content.y + (content.height - size.height) * share;
    placed.height = size.height;
    return placed;
}

constexpr stx::Array<PropertyEnumChoiceSpec, 9U> content_alignment_enum_choices{{
    {"top_left", 0}, {"top_center", 1}, {"top_right", 2}, {"middle_left", 3}, {"middle_center", 4},
    {"middle_right", 5}, {"bottom_left", 6}, {"bottom_center", 7}, {"bottom_right", 8},
}};
constexpr PropertyEnumerationSpec content_alignment_enum_spec{
    "content_alignment", content_alignment_enum_choices, false};
constexpr PropertyEnumerationSource content_alignment_enum = &property_enumeration<content_alignment_enum_spec>;

std::vector<std::string_view> button_text_lines(std::string_view text) {
    std::vector<std::string_view> result;
    if (text.empty()) {
        return result;
    }
    std::size_t start = 0;
    for (;;) {
        const std::size_t end = text.find('\n', start);
        std::string_view line = text.substr(start, end == std::string_view::npos ? end : end - start);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        result.push_back(line);
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
    }
    return result;
}

// The extent of a text block `text` and an image `image` placed by
// `relation`, `gap` apart when side by side or stacked.
Size combined_content_size(TextImageRelation relation, Size text, Size image, double gap) noexcept {
    switch (relation) {
    case TextImageRelation::image_before_text:
    case TextImageRelation::text_before_image: {
        const Size beside{image.width + gap + text.width, std::max(image.height, text.height)};
        return beside;
    }
    case TextImageRelation::image_above_text:
    case TextImageRelation::text_above_image: {
        const Size stacked{std::max(image.width, text.width), image.height + gap + text.height};
        return stacked;
    }
    case TextImageRelation::overlay: {
        const Size overlaid{std::max(image.width, text.width), std::max(image.height, text.height)};
        return overlaid;
    }
    }
    // A relation outside the enumeration overlays the two.
    const Size overlaid{std::max(image.width, text.width), std::max(image.height, text.height)};
    return overlaid;
}
}

ButtonBase::ButtonBase(StableId stable_id, std::string initial_text)
    : Control(std::move(stable_id)) {
    text = std::move(initial_text);
    focusable = true;
    // As in WinForms, a button raises no DoubleClick: each press it counts
    // as part of a double-click is a Click of its own.
    Control::set_style(ControlStyles::standard_double_click, false);
    cursor = stxlib::Optional<CursorKind>::of(CursorKind::hand);
    // Its routine draws the parts its declaration gives (stage C, 2.10).
    paint_declared_parts(typeid(ButtonBase));
}

bool ButtonBase::should_serialize_image() const noexcept {
    return image_.value != 0U || image_index_ >= 0 || !image_key_.empty();
}

void ButtonBase::set_style(BasicControlStyle style) {
    require_mutable();
    const BasicControlStyle* const current = style_override_.value();
    if (current != nullptr && *current == style) {
        return;
    }
    style_override_.set(style);
    invalidate(Dirty::paint | Dirty::semantics);
}

const BasicControlStyle& ButtonBase::style() const noexcept {
    const BasicControlStyle* const own = style_override_.value();
    if (own != nullptr) {
        return *own;
    }
    return product::basic_style(*this);
}

void ButtonBase::clear_style() {
    require_mutable();
    if (style_override_.absent()) {
        return;
    }
    style_override_.reset();
    invalidate(Dirty::paint | Dirty::semantics);
}

void ButtonBase::set_visual_recipes(ControlStateRecipes recipes) {
    require_mutable();
    if (!valid_control_state_recipes(recipes)) {
        throw std::invalid_argument("Button visual recipes are invalid");
    }
    if (visual_recipes_override_ && *visual_recipes_override_ == recipes) {
        return;
    }
    visual_recipes_override_ = std::move(recipes);
    invalidate(Dirty::paint | Dirty::semantics);
}

void ButtonBase::clear_visual_recipes() {
    require_mutable();
    if (!visual_recipes_override_) {
        return;
    }
    visual_recipes_override_.reset();
    invalidate(Dirty::paint | Dirty::semantics);
}

void ButtonBase::set_connection_topology(
    stxlib::Optional<ConnectedControlTopology> topology) {
    require_mutable();
    const ConnectedControlTopology* const authored = topology.value();
    if (authored != nullptr && !valid_connected_control_topology(*authored)) {
        throw std::invalid_argument(
            "ButtonBase connection topology requires count >= 2 and index < count");
    }
    if (connection_topology_ == topology) {
        return;
    }
    connection_topology_ = topology;
    invalidate(Dirty::paint | Dirty::semantics);
}

namespace {

// A stock icon's size on a button: its fixed size, else 16 units (the
// toolbar and menu icon size), at which the nearest variant is shown.
Size stock_button_image_size(ImageId image) noexcept {
    const stxlib::Optional<StockIconImage> icon = stock_icon_image_parts(image);
    if (icon.absent()) {
        return {};
    }
    const double side = ((*icon.value())).size.present() ? static_cast<double>((*((*icon.value())).size.value())) : 16.0;
    return {side, side};
}

} // namespace

// The image's write, as set_image was: an ID must be live in the button's
// Window; a direct image replaces an image-list index or key.
void ButtonBase::write_view(const decltype(image)&, ImageId incoming) {
    require_mutable();
    if (incoming.value != 0U && !is_stock_icon_image(incoming) && window() != nullptr &&
        (*window()).image_resources().find(incoming).absent()) {
        throw std::invalid_argument("Button image ID is not live in its Window");
    }
    if (image_ == incoming && image_index_ == -1 && image_key_.empty()) {
        return;
    }
    image_ = incoming;
    image_index_ = -1;
    image_key_.clear();
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

ImageId ButtonBase::read_view(const decltype(image)&) const {
    return image_;
}

void ButtonBase::clear_image() {
    image = ImageId{};
}

void ButtonBase::set_image_list(std::shared_ptr<ImageList> image_list) {
    require_mutable();
    if (image_list && !(*image_list).is_alive()) {
        throw std::invalid_argument("Button requires a live ImageList");
    }
    if (image_list && window() != nullptr &&
        !(*image_list).belongs_to(*window())) {
        throw std::invalid_argument(
            "Button and ImageList must belong to the same Window");
    }
    if (image_list && image_index_ >= 0 &&
        static_cast<std::size_t>(image_index_) >= (*image_list).count()) {
        throw std::out_of_range(
            "Button image index is outside the assigned ImageList");
    }
    if (image_list_ == image_list) {
        return;
    }
    image_list_changed_.disconnect();
    image_list_ = std::move(image_list);
    if (image_list_) {
        image_list_changed_ = (*image_list_).changed().subscribe(
            *this,
            Delegate<const ImageListChange&>::bind<
                ButtonBase, &ButtonBase::on_image_list_changed>(*this));
    }
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

void ButtonBase::on_image_list_changed(const ImageListChange&) {
    if (is_alive()) {
        invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    }
}

void ButtonBase::set_image_index(std::int32_t image_index) {
    require_mutable();
    if (image_index < -1) {
        throw std::out_of_range("Button image index must be -1 or nonnegative");
    }
    if (image_index >= 0 && image_list_ &&
        static_cast<std::size_t>(image_index) >= (*image_list_).count()) {
        throw std::out_of_range("Button image index is outside its ImageList");
    }
    if (image_index_ == image_index && image_.value == 0U && image_key_.empty()) {
        return;
    }
    image_ = {};
    image_key_.clear();
    image_index_ = image_index;
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

void ButtonBase::set_image_key(std::string image_key) {
    require_mutable();
    if (image_key.size() > 256U) {
        throw std::invalid_argument("Button image key exceeds 256 bytes");
    }
    if (!image_key.empty() && !validate_utf8(image_key).valid()) {
        throw std::invalid_argument("Button image key must be valid UTF-8");
    }
    if (std::string_view(image_key_) == image_key && image_.value == 0U && image_index_ == -1) {
        return;
    }
    image_ = {};
    image_index_ = -1;
    image_key_ = std::move(image_key);
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

std::string ButtonBase::display_text() const {
    return use_mnemonic.read() ? parse_mnemonic_text(text.read()).display_text : text.read();
}

bool ButtonBase::perform_click() {
    const Control::Ptr retained = weak_from_this().lock();
    if (!prepare_command_activation()) {
        return false;
    }
    detail::call_out_last_to(&ButtonBase::on_activate, *this);
    return true;
}

bool ButtonBase::perform_dialog_command() { return perform_click(); }

void ButtonBase::on_attached_to_window() {
    Control::on_attached_to_window();
    if (image_list_ && !(*image_list_).belongs_to(*window())) {
        throw std::logic_error("Button cannot attach to a different ImageList Window");
    }
    if (image_.value != 0U && !is_stock_icon_image(image_) && (*window()).image_resources().find(image_).absent()) {
        throw std::logic_error("Button cannot attach with a foreign or stale image ID");
    }
}

Size ButtonBase::measure(Size available) {
    const Size measured = measure_button(available, 10.0);
    return measured;
}

Size ButtonBase::measure_button(Size available, double inline_space) {
    const Rect requested = requested_bounds();
    const FontSpec resolved_font = text_font(font.read());
    const std::string display = display_text();
    const std::vector<std::string_view> lines = button_text_lines(display);
    // Measured with the window's text engine (the estimate while detached),
    // and each line as tall as paint sets it (paint_button_content's line
    // height).
    double text_width = 0.0;
    double line_height = resolved_font.size * text_line_spacing.read();
    for (const std::string_view line : lines) {
        const TextExtent extent = measure_text_extent_utf8(line, resolved_font);
        text_width = std::max(text_width, extent.logical_size.width);
        line_height = std::max(line_height, extent.logical_size.height);
    }
    const double text_height = static_cast<double>(lines.size()) * line_height;
    Size image_size{};
    if (is_stock_icon_image(image_)) {
        image_size = stock_button_image_size(image_);
    } else if (image_.value != 0U) {
        if (window() != nullptr) {
            const stxlib::Optional<ImageResourceView> resource = (*window()).image_resources().find(image_);
            if (resource.present()) {
                image_size = {static_cast<double>(((*resource.value())).metadata.width),
                              static_cast<double>(((*resource.value())).metadata.height)};
            }
        }
    } else if (image_list_ && (*image_list_).is_alive() &&
               (!image_key_.empty() || image_index_ >= 0)) {
        image_size = (*image_list_).image_size();
    }
    const bool has_text = text_width > 0.0;
    const bool has_image = image_size.width > 0.0 && image_size.height > 0.0;
    const double gap = has_text && has_image ? image_gap.read() : 0.0;
    Size content{text_width, text_height};
    if (has_image) {
        content = combined_content_size(text_image_relation.read(), {text_width, text_height},
                                        image_size, gap);
    }
    const double mark_column = face_layer().leading_mark != PartMark::none ? leading_mark_column : 0.0;
    const double preferred_width = requested.width > 0.0
        ? requested.width
        : content.width + mark_column + content_padding.read().left + content_padding.read().right + inline_space;
    const double preferred_height = requested.height > 0.0
        ? requested.height
        : std::max(24.0, content.height + content_padding.read().top +
                                     content_padding.read().bottom + 4.0);
    return {std::min(available.width, preferred_width),
            std::min(available.height, preferred_height)};
}

stxlib::Optional<double> ButtonBase::first_baseline(const double width) {
    const stxlib::Optional<double> first = label_baseline(width, false);
    return first;
}

stxlib::Optional<double> ButtonBase::last_baseline(const double width) {
    const stxlib::Optional<double> last = label_baseline(width, true);
    return last;
}

stxlib::Optional<double> ButtonBase::label_baseline(const double width, const bool last) {
    const std::string display = display_text();
    if (display.empty()) {
        return stxlib::Optional<double>::none();
    }
    // The text block's place in a face the height the button measures at
    // `width`: the check and radio faces beside their wells share the
    // button's top and height, so only the block's vertical place matters.
    const double height = measure_for_layout(width_given_query(width)).height;
    const ContentLayout layout = published_content_layout(Rect{0.0, 0.0, width, height}, false, false);
    if (layout.text.absent()) {
        return stxlib::Optional<double>::none();
    }
    const FontSpec resolved_font = text_font(font.read());
    const std::size_t lines = button_text_lines(display).size();
    const double index = last && lines > 0U ? static_cast<double>(lines - 1U) : 0.0;
    const double baseline = (*layout.text.value()).y + index * layout.line_height +
                            std::max(resolved_font.size, layout.line_height * 0.82);
    return stxlib::Optional<double>::of(baseline);
}

Rect ButtonBase::local_bounds() const noexcept {
    const Rect arranged = committed_arranged_bounds();
    return {0.0, 0.0, arranged.width, arranged.height};
}

bool ButtonBase::focus_cue_visible() const noexcept {
    // The surface's facts, from the segment that indexes the button: in a
    // window or a sub-surface alike. Only the surface's focused control
    // shows the cue, and only while the surface shows cues.
    if (!focused_in_surface()) {
        return false;
    }
    const bool shown = surface_focus_cue_visible();
    return shown;
}

ImageListResolution ButtonBase::resolved_button_image(bool selected) const noexcept {
    ImageListResolution result;
    const ImageVisualState state = !effectively_enabled()
        ? ImageVisualState::disabled
        : pressed_visual() ? ImageVisualState::pressed
        : hovered_visual() ? ImageVisualState::hot
        : selected ? ImageVisualState::selected
                   : ImageVisualState::normal;
    result.requested_state = state;
    result.requested_scale = surface_scale();
    if (is_stock_icon_image(image_)) {
        // A stock icon (E10) is drawn by paint_part from its vectors, at
        // the window's scale: no registry entry, no image-list state.
        result.image = image_;
        result.source_size = stock_button_image_size(image_);
        result.resolved_state = ImageVisualState::normal;
        result.resolved_scale = result.requested_scale;
        return result;
    }
    if (image_.value != 0U && window() != nullptr) {
        const stxlib::Optional<ImageResourceView> resource = (*window()).image_resources().find(image_);
        if (resource.absent()) {
            return result;
        }
        result.image = image_;
        result.source_size = {static_cast<double>(((*resource.value())).metadata.width),
                              static_cast<double>(((*resource.value())).metadata.height)};
        result.resolved_state = ImageVisualState::normal;
        result.resolved_scale = 1.0;
        return result;
    }
    if (!image_list_ || !(*image_list_).is_alive() || window() == nullptr ||
        !(*image_list_).belongs_to(*window())) {
        return result;
    }
    if (!image_key_.empty()) {
        return (*image_list_).resolve(image_key_, state, surface_scale());
    }
    if (image_index_ >= 0) {
        return (*image_list_).resolve(static_cast<std::size_t>(image_index_), state,
                                    surface_scale());
    }
    return result;
}

Rect ButtonBase::content_box(Rect face, bool command_alignment) const noexcept {
    const double command_leading = command_alignment ? 6.0 : 0.0;
    // A leading mark's column comes off the inline start: the left, or the
    // right under RightToLeft.
    const double mark_column = face_layer().leading_mark != PartMark::none ? leading_mark_column : 0.0;
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    const double left_column = mirrored ? 0.0 : mark_column;
    const Rect content{
        face.x + content_padding.read().left + command_leading + left_column,
        face.y + content_padding.read().top,
        std::max(0.0, face.width - content_padding.read().left -
                          content_padding.read().right - command_leading - mark_column),
        std::max(0.0, face.height - content_padding.read().top -
                          content_padding.read().bottom)};
    return content;
}

ButtonBase::FaceLayer ButtonBase::face_layer() const noexcept {
    const FaceLayer none{};
    return none;
}

// The mark sits centred in its column, beside the content box, which
// content_box has already narrowed past it.
void ButtonBase::paint_leading_mark(Painter& painter, Rect face, PartMark mark, bool command_alignment,
                                    ControlVisualRole family, AnatomyStateSet states, Point offset) const {
    if (mark == PartMark::none) {
        return;
    }
    const Rect content = content_box(face, command_alignment);
    if (content.height <= 0.0) {
        return;
    }
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    const double column_left = mirrored ? content.x + content.width : content.x - leading_mark_column;
    const double side = std::min(leading_mark_side, content.height);
    const double gap = leading_mark_column - leading_mark_side;
    const double mark_left = mirrored ? column_left + gap : column_left;
    const double mark_top = content.y + std::floor((content.height - side) * 0.5);
    PartPaint glyph;
    glyph.family = family;
    glyph.role = PartRole::glyph;
    glyph.mark = mark;
    glyph.states = states;
    glyph.bounds = Rect{mark_left + offset.x, mark_top + offset.y, side, side};
    // Not in the anatomy: keyed by what it draws (stage C, 2.10).
    glyph.key.set(PartKey{"leading_mark", {}, {}});
    paint_part(painter, *this, glyph);
}

ButtonBase::ContentLayout ButtonBase::layout_content(
    Rect content, std::span<const Size> line_sizes, FontSpec line_font,
    bool selected, bool command_alignment) const {
    ContentLayout layout;
    double text_width = 0.0;
    double line_height = line_font.size * text_line_spacing.read();
    for (std::size_t index = 0; index < line_sizes.size(); ++index) {
        text_width = std::max(text_width, line_sizes[index].width);
        line_height = std::max(line_height, line_sizes[index].height);
    }
    layout.line_height = line_height;
    const Size text_size{text_width,
                         static_cast<double>(line_sizes.size()) * line_height};
    const ImageListResolution image = resolved_button_image(selected);
    Size image_size{};
    if (image) {
        image_size = image_list_ && image_.value == 0U
            ? (*image_list_).image_size() : image.source_size;
    }
    const bool has_text = text_size.width > 0.0 && text_size.height > 0.0;
    const bool has_image = image && image_size.width > 0.0 &&
                           image_size.height > 0.0;
    // Under RightToLeft the alignments and the text-image order mirror, as
    // Windows Forms places them.
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    const ContentAlignment authored_alignment = command_alignment
        ? ContentAlignment::middle_left : text_alignment.read();
    const ContentAlignment group_alignment =
        mirrored ? mirrored_content_alignment(authored_alignment) : authored_alignment;
    const ContentAlignment placed_image_alignment =
        mirrored ? mirrored_content_alignment(image_alignment.read()) : image_alignment.read();
    const TextImageRelation relation =
        mirrored ? mirrored_text_image_relation(text_image_relation.read()) : text_image_relation.read();
    const double gap = has_text && has_image ? image_gap.read() : 0.0;

    if (has_text && has_image && relation != TextImageRelation::overlay) {
        const bool horizontal =
            relation == TextImageRelation::image_before_text ||
            relation == TextImageRelation::text_before_image;
        const Size group_size = horizontal
            ? Size{image_size.width + gap + text_size.width,
                   std::max(image_size.height, text_size.height)}
            : Size{std::max(image_size.width, text_size.width),
                   image_size.height + gap + text_size.height};
        const Rect group = aligned_text_block(content, group_size, group_alignment);
        if (horizontal) {
            const bool image_first = relation == TextImageRelation::image_before_text;
            const double image_x = image_first ? group.x
                                               : group.x + text_size.width + gap;
            const double text_x = image_first ? group.x + image_size.width + gap
                                              : group.x;
            layout.image.set(Rect{image_x,
                                   group.y + (group.height - image_size.height) * 0.5,
                                   image_size.width, image_size.height});
            layout.text.set(Rect{text_x,
                                  group.y + (group.height - text_size.height) * 0.5,
                                  text_size.width, text_size.height});
        } else {
            const bool image_first = relation == TextImageRelation::image_above_text;
            const double image_y = image_first ? group.y
                                               : group.y + text_size.height + gap;
            const double text_y = image_first ? group.y + image_size.height + gap
                                              : group.y;
            layout.image.set(Rect{group.x + (group.width - image_size.width) * 0.5,
                                   image_y, image_size.width, image_size.height});
            layout.text.set(Rect{group.x + (group.width - text_size.width) * 0.5,
                                  text_y, text_size.width, text_size.height});
        }
    } else {
        if (has_image) {
            layout.image.set(aligned_rect(content, image_size, placed_image_alignment));
        }
        if (has_text) {
            layout.text.set(aligned_text_block(content, text_size, group_alignment));
        }
    }
    return layout;
}

ButtonBase::ContentLayout ButtonBase::published_content_layout(
    Rect face, bool selected, bool command_alignment) const {
    const Rect content = content_box(face, command_alignment);
    if (content.empty()) {
        ContentLayout empty;
        return empty;
    }
    const FontSpec resolved_font = text_font(font.read());
    const std::string display = display_text();
    const std::vector<std::string_view> lines = button_text_lines(display);
    std::vector<Size> line_sizes(lines.size());
    for (std::size_t index = 0; index < lines.size(); ++index) {
        // The host installs its raster painter as the window's text metrics,
        // so this matches what paint measures; a detached control estimates.
        const ResolvedTextLayout measured = window() != nullptr
            ? (*window()).resolve_text_layout_utf8(lines[index], resolved_font)
            : estimate_text_layout_utf8(lines[index], resolved_font);
        line_sizes[index] = measured.logical_size;
    }
    const ContentLayout layout =
        layout_content(content, line_sizes, resolved_font, selected, command_alignment);
    return layout;
}

void ButtonBase::paint_button_content(Painter& painter, const PartGeometry& icon_part,
                                      const PartGeometry& label_part, std::string_view shown_text,
                                      const ButtonContentInk& ink, bool selected) const {
    const FontSpec resolved_font = text_font(font.read());
    const std::vector<std::string_view> lines = button_text_lines(shown_text);
    std::vector<Size> line_sizes(lines.size());
    for (std::size_t index = 0; index < lines.size(); ++index) {
        line_sizes[index] = painter.measure_text_utf8(lines[index], resolved_font);
    }
    // The rectangles are the declaration's (declare_content_drawn); the
    // line height is layout_content's own rule, which places the lines
    // inside the label part.
    const Rect image_rect = icon_part.drawn_bounds();
    const Rect text_rect = label_part.drawn_bounds();
    double line_height = resolved_font.size * text_line_spacing.read();
    for (const Size& size : line_sizes) {
        line_height = std::max(line_height, size.height);
    }

    if (!image_rect.empty()) {
        const ImageListResolution image = resolved_button_image(selected);
        // The icon role dims a disabled button's image; an image list's own
        // disabled image is already the disabled look, so it is drawn as
        // given, in the image role.
        const bool authored_disabled = image.resolved_state == ImageVisualState::disabled;
        PartPaint icon;
        icon.family = ink.family;
        icon.role = authored_disabled ? PartRole::image : PartRole::icon;
        icon.image = image.image;
        icon.bounds = image_rect;
        icon.states = icon_part.drawn_state_set();
        // A solitary stock glyph takes its own declared slot. Ordinary
        // image content and labelled icons retain the authored alignment.
        const bool centred = image_alignment.read() == ContentAlignment::middle_center;
        const bool feature = !authored_disabled && shown_text.empty() && centred && is_stock_icon_image(image.image);
        if (feature && find_part(anatomy(), "glyph").present()) {
            icon.role = PartRole::glyph;
            icon.key.set(PartKey{"glyph", {}, {}});
        } else {
            icon.key.set(PartKey{"icon", {}, {}});
        }
        paint_part(painter, *this, icon);
    }
    if (!text_rect.empty()) {
        // Each line within the block, aligned as layout_content placed the
        // block (mirrored under RightToLeft).
        const ContentAlignment authored_alignment = text_alignment.read();
        const ContentAlignment line_alignment = effective_layout_direction() == LayoutDirection::right_to_left
            ? mirrored_content_alignment(authored_alignment) : authored_alignment;
        for (std::size_t index = 0; index < lines.size(); ++index) {
            const Size measured = line_sizes[index];
            double x = text_rect.x;
            if (line_alignment == ContentAlignment::top_center ||
                line_alignment == ContentAlignment::middle_center ||
                line_alignment == ContentAlignment::bottom_center) {
                x += (text_rect.width - measured.width) * 0.5;
            } else if (line_alignment == ContentAlignment::top_right ||
                       line_alignment == ContentAlignment::middle_right ||
                       line_alignment == ContentAlignment::bottom_right) {
                x += text_rect.width - measured.width;
            }
            // The label part centres its line box on its bounds, so the
            // bounds are that box, placed to keep the layout's baseline.
            const double box_height = std::max(measured.height, resolved_font.size * 1.2);
            const double box_ascent = std::max(resolved_font.size, box_height * 0.82);
            const double baseline = text_rect.y + static_cast<double>(index) * line_height +
                                    std::max(resolved_font.size, line_height * 0.82);
            const double right = std::max(x + measured.width, text_rect.x + text_rect.width);
            PartPaint label;
            label.family = ink.family;
            label.role = PartRole::label;
            label.states = label_part.drawn_state_set();
            label.text = lend_paint_text(lines[index]);
            label.font = resolved_font;
            label.bounds = {x, baseline - box_ascent, right - x, box_height};
            label.authored_foreground = ink.authored;
            // Each line is a piece of the label part (whose rectangle is
            // the whole text block), keyed under the piece name "line".
            label.key.set(PartKey{"label", "line", stxlib::Optional<std::size_t>::of(index)});
            paint_part(painter, *this, label);
        }
    }
}

namespace {

constexpr stx::Array<PartField<ButtonBase::Parts>, 5> button_base_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &ButtonBase::Parts::region},
    {.declaration = {.name = "face", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &ButtonBase::Parts::face},
    {.declaration = {.name = "icon", .role = PartRole::icon, .composed_from = {}, .states = {}},
     .member = &ButtonBase::Parts::icon},
    {.declaration = {.name = "label", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &ButtonBase::Parts::label},
    {.declaration = {.name = "focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &ButtonBase::Parts::focus},
}};

constexpr stx::Array<StateField<ButtonBase::States>, 9> button_base_state_fields{{
    {.state = AnatomyState::normal, .member = &ButtonBase::States::normal},
    {.state = AnatomyState::hot, .member = &ButtonBase::States::hot},
    {.state = AnatomyState::pressed, .member = &ButtonBase::States::pressed},
    {.state = AnatomyState::enabled, .member = &ButtonBase::States::enabled},
    {.state = AnatomyState::disabled, .member = &ButtonBase::States::disabled},
    {.state = AnatomyState::focused, .member = &ButtonBase::States::focused},
    {.state = AnatomyState::focus_visible, .member = &ButtonBase::States::focus_visible},
    {.state = AnatomyState::open, .member = &ButtonBase::States::open},
    {.state = AnatomyState::closed, .member = &ButtonBase::States::closed},
}};

constexpr stx::Array<PartDeclaration, 5> button_base_parts =
    part_declarations(button_base_part_fields);
constexpr stx::Array<AnatomyState, 9> button_base_states =
    state_declarations(button_base_state_fields);

constexpr ControlAnatomy button_base_anatomy{
    .control_id = "button_base",
    .parts = button_base_parts,
    .states = button_base_states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

const ControlAnatomy& ButtonBase::anatomy() const noexcept {
    return button_base_anatomy;
}

void ButtonBase::publish_part_geometry(std::span<PartGeometry> geometry) const {
    Parts record = push_button_parts(false, false);
    declare_themed_drawn(record, ControlVisualRole::button, false, false, false);
    write_parts(anatomy(), button_base_part_fields, record, geometry);
}

ButtonBase::Parts ButtonBase::push_button_parts(bool selected,
                                                bool command_alignment) const {
    const Rect bounds = local_bounds();
    const ContentLayout layout =
        published_content_layout(bounds, selected, command_alignment);
    Parts record;
    record.region = PartGeometry::from_bounds(bounds);
    record.face = PartGeometry::from_bounds(bounds);
    if (layout.image.present()) {
        record.icon = PartGeometry::from_bounds(*layout.image.value());
    }
    if (layout.text.present()) {
        record.label = PartGeometry::from_bounds(*layout.text.value());
    }
    // A cue part publishes the face it marks. Where the ring is stroked
    // relative to it is a theme recipe parameter until the engine (T2)
    // owns cue geometry.
    record.focus = PartGeometry::from_bounds(bounds);
    return record;
}

// What paint_themed_button computes for the face, the cues and the
// content, from the same recipe: the face at the recipe's visual offset in
// the button's states (with the layer's state when the program's recipes
// or a join draw it), the cues and the content with the layer's state too
// (the lit face adds it before them), the content moved by the pressed
// content offset.
void ButtonBase::declare_themed_drawn(Parts& record, ControlVisualRole role, bool default_cue,
                                      bool command_alignment, bool selected) const {
    const Rect bounds = local_bounds();
    const ControlVisualContext context = visual_context({.hovered = hovered_visual(), .pressed = pressed_visual(), .selected = selected, .focused = focus_cue_visible(), .defaulted = default_cue});
    const ControlVisualRecipe& recipe = resolve_visual_recipe(role, context);
    const Rect visual_bounds{
        bounds.x + recipe.visual_offset.x,
        bounds.y + recipe.visual_offset.y,
        bounds.width,
        bounds.height,
    };
    const bool engine_drawn = !visual_recipes_override_ && connection_topology_.absent();
    AnatomyStateSet states;
    if (hovered_visual()) {
        states.insert(AnatomyState::hot);
    }
    if (pressed_visual()) {
        states.insert(AnatomyState::pressed);
    }
    if (selected) {
        states.insert(AnatomyState::selected);
    }
    if (focus_cue_visible()) {
        states.insert(AnatomyState::focus_visible);
    }
    if (default_cue) {
        states.insert(AnatomyState::preselect);
    }
    if (!effectively_enabled()) {
        states.insert(AnatomyState::disabled);
    }
    const FaceLayer layer = face_layer();
    if (!engine_drawn && layer.state.present()) {
        states.insert(*layer.state.value());
    }
    AnatomyStateSet cue_states = states;
    if (layer.state.present()) {
        cue_states.insert(*layer.state.value());
    }
    const Point offset = context.surface == ControlSurfaceState::pressed
        ? recipe.pressed_content_offset : Point{};
    record.face.drawn.set(visual_bounds);
    record.face.drawn_states.set(states);
    record.focus.drawn.set(visual_bounds);
    record.focus.drawn_states.set(cue_states);
    declare_content_drawn(record.icon, record.label, visual_bounds, selected, command_alignment, offset,
                          cue_states);
}

// What paint_flat_button computes: the focus cue at the bounds in the
// button's states, the content laid out unselected and not command-aligned
// in those states and the layer's.
void ButtonBase::declare_flat_drawn(Parts& record) const {
    const Rect bounds = local_bounds();
    AnatomyStateSet states;
    if (hovered_visual()) {
        states.insert(AnatomyState::hot);
    }
    if (pressed_visual()) {
        states.insert(AnatomyState::pressed);
    }
    if (focus_cue_visible()) {
        states.insert(AnatomyState::focus_visible);
    }
    if (!effectively_enabled()) {
        states.insert(AnatomyState::disabled);
    }
    record.focus.drawn_states.set(states);
    AnatomyStateSet content_states = states;
    const FaceLayer layer = face_layer();
    if (layer.state.present()) {
        content_states.insert(*layer.state.value());
    }
    declare_content_drawn(record.icon, record.label, bounds, false, false, Point{}, content_states);
}

void ButtonBase::declare_content_drawn(PartGeometry& icon, PartGeometry& label, Rect face, bool selected,
                                       bool command_alignment, Point offset,
                                       AnatomyStateSet label_states) const {
    const ContentLayout layout = published_content_layout(face, selected, command_alignment);
    const Rect image = layout.image.value_or(Rect{});
    const Rect text = layout.text.value_or(Rect{});
    const Rect drawn_image = image.empty() ? Rect{} : Rect{image.x + offset.x, image.y + offset.y, image.width, image.height};
    const Rect drawn_text = text.empty() ? Rect{} : Rect{text.x + offset.x, text.y + offset.y, text.width, text.height};
    icon.drawn.set(drawn_image);
    label.drawn.set(drawn_text);
    AnatomyStateSet icon_states;
    if (!effectively_enabled()) {
        icon_states.insert(AnatomyState::disabled);
    }
    icon.drawn_states.set(icon_states);
    label.drawn_states.set(label_states);
}

AnatomyStateSet ButtonBase::button_anatomy_states() const {
    AnatomyStateSet states = base_anatomy_states();
    // Hot and pressed are independent; the theme applies the surface
    // precedence of design language §8.4 rule 1.
    if (pressed_visual()) {
        states.erase(AnatomyState::normal);
        states.insert(AnatomyState::pressed);
    }
    if (hovered_visual()) {
        states.erase(AnatomyState::normal);
        states.insert(AnatomyState::hot);
    }
    const bool* expanded = expanded_state.read().value();
    if (expanded != nullptr) {
        if (*expanded) {
            states.insert(AnatomyState::open);
        } else {
            states.insert(AnatomyState::closed);
        }
    }
    return states;
}

AnatomyStateSet ButtonBase::anatomy_states() const {
    return button_anatomy_states();
}

ButtonBase::Parts ButtonBase::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), button_base_part_fields, published.parts(), record);
    return record;
}

ButtonBase::States ButtonBase::states() const {
    States record;
    read_states(button_base_state_fields, anatomy_states(), record);
    return record;
}

void ButtonBase::paint_themed_button(Painter& painter,
                                     ControlVisualRole role,
                                     bool default_cue,
                                     bool command_alignment,
                                     bool selected,
                                     stxlib::Optional<AuthoredButtonColours> authored) const {
    const ControlVisualContext context = visual_context({.hovered = hovered_visual(), .pressed = pressed_visual(), .selected = selected, .focused = focus_cue_visible(), .defaulted = default_cue});
    const ControlVisualRecipe& recipe = resolve_visual_recipe(role, context);
    const ButtonBase::Parts declared = parts();
    const Rect visual_bounds = declared.face.drawn_bounds();
    const BasicControlStyle* const own = style_override_.value();
    if (own != nullptr && authored.absent()) {
        authored.set(AuthoredButtonColours{(*own).face, (*own).text});
    }
    const bool engine_drawn = !visual_recipes_override_ && connection_topology_.absent();
    // The face, the cues and the content are parts the theme's engine draws,
    // so a theme's `::part(face)`, `::part(label)` and `::part(focus)` rules
    // select them; the states give the recipe context above. Drawn by the
    // program's own recipes or joined, the face takes no layer, but the
    // cues and content still take its state (the declaration's face states
    // carry it then).
    AnatomyStateSet states = declared.face.drawn_state_set();
    const FaceLayer layer = face_layer();
    if (engine_drawn) {
        PartPaint face;
        face.family = role;
        face.role = PartRole::face;
        face.bounds = visual_bounds;
        face.states = states;
        face.key.set(PartKey{"face", {}, {}});
        const AuthoredButtonColours* const colours = authored.value();
        if (colours != nullptr) {
            face.authored_background.set((*colours).face);
            face.authored_foreground.set((*colours).text);
        }
        paint_part(painter, *this, face);
        if (layer.state.present()) {
            // The face in the layer's state over the plain face, at the
            // layer's level, bounded by the face; it keeps its own record
            // so that the plain face's transitions stay.
            states.insert(*layer.state.value());
            PartPaint lit = face;
            lit.states = states;
            lit.key.set(PartKey{"face", "layer", {}});
            const double level = std::clamp(layer.level, 0.0, 1.0);
            painter.begin_group(PaintGroup{.bounds = visual_bounds, .opacity = level});
            paint_part(painter, *this, lit);
            painter.end_group();
        }
        // The default ring first, then the focus ring over it, in the
        // theme's own cue colours.
        PartPaint cue;
        cue.family = role;
        cue.bounds = visual_bounds;
        cue.states = states;
        cue.role = PartRole::preselect;
        cue.key.set(PartKey{"preselect", {}, {}});
        paint_part(painter, *this, cue);
        cue.role = PartRole::focus;
        cue.key.set(PartKey{"focus", {}, {}});
        paint_part(painter, *this, cue);
    } else {
        paint_connected_surface_material(
            painter, visual_bounds, recipe.material, connection_topology_);
        // Connection shapes the physical stock only. Focus/default ownership is
        // still per control, so a joined segment's cues are square rather
        // than implying that the whole joined instrument owns one focus
        // identity. The default ring first, then the focus ring over it: from
        // the program's own recipes when it set them, else as parts.
        if (visual_recipes_override_) {
            ControlVisualRecipe cue_recipe = recipe;
            if (connection_topology_.present()) {
                cue_recipe.material.corner_radius = 0.0;
            }
            paint_theme_cues(painter, *this, visual_bounds, cue_recipe, context);
        } else {
            PartPaint cue;
            cue.family = role;
            cue.bounds = visual_bounds;
            cue.states = states;
            cue.corner_radius.set(0.0);
            // A joined segment's cues are not the control's own preselect
            // and focus parts: keyed by what they draw (stage C, 2.10).
            cue.role = PartRole::preselect;
            cue.key.set(PartKey{"joined_preselect", {}, {}});
            paint_part(painter, *this, cue);
            cue.role = PartRole::focus;
            cue.key.set(PartKey{"joined_focus", {}, {}});
            paint_part(painter, *this, cue);
        }
    }
    const Point offset = context.surface == ControlSurfaceState::pressed
        ? recipe.pressed_content_offset : Point{};
    // Authored text stands while the button is enabled; a disabled button
    // keeps the theme's disabled ink (T4-1). Per-control recipes give their
    // own text colour the same way.
    ButtonContentInk ink;
    ink.family = role;
    ink.states = states;
    const AuthoredButtonColours* const authored_colours = authored.value();
    if (authored_colours != nullptr) {
        ink.authored.set((*authored_colours).text);
    } else if (!engine_drawn) {
        ink.authored.set(recipe.text);
    }
    paint_leading_mark(painter, visual_bounds, layer.leading_mark, command_alignment, role, states, offset);
    const std::string display = display_text();
    paint_button_content(painter, declared.icon, declared.label, display, ink, selected);
}

void ButtonBase::paint_flat_button(Painter& painter, Rect bounds, double border_width) const {
    const ButtonBase::Parts declared = parts();
    // The face: the control's own back colour, else the style override's
    // light face, else none. The ink: its fore colour, else the override's
    // text, else the theme's.
    const BasicControlStyle* const override_style = style_override_.value();
    const bool authored = override_style != nullptr;
    const BasicControlStyle& colours = style();
    const Color* own_face = back_color.read().value();
    const Color* own_ink = fore_color.read().value();
    if (own_face != nullptr) {
        painter.fill_rect(bounds, *own_face);
    } else if (authored && (*override_style).face_light.alpha != 0U) {
        painter.fill_rect(bounds, (*override_style).face_light);
    }
    const Color ink = own_ink != nullptr ? *own_ink : authored ? (*override_style).text : colours.text;
    // WinForms derives the hover and pressed faces from the face; a veil of
    // the ink stands for both (12% hot, 24% pressed).
    if (effectively_enabled() && (hovered_visual() || pressed_visual())) {
        const std::uint8_t veil = pressed_visual() ? std::uint8_t{61} : std::uint8_t{31};
        painter.fill_rect(bounds, Color::rgba(ink.red, ink.green, ink.blue, veil));
    }
    if (border_width > 0.0) {
        const Color edge = (own_ink != nullptr) || authored ? ink : colours.border;
        const double inset = border_width / 2.0;
        const Rect stroke{bounds.x + inset, bounds.y + inset,
                          std::max(0.0, bounds.width - border_width),
                          std::max(0.0, bounds.height - border_width)};
        painter.stroke_rect(stroke, edge, border_width);
    }
    AnatomyStateSet states;
    if (hovered_visual()) {
        states.insert(AnatomyState::hot);
    }
    if (pressed_visual()) {
        states.insert(AnatomyState::pressed);
    }
    if (focus_cue_visible()) {
        states.insert(AnatomyState::focus_visible);
    }
    if (!effectively_enabled()) {
        states.insert(AnatomyState::disabled);
    }
    PartPaint cue;
    cue.family = ControlVisualRole::button;
    cue.bounds = declared.focus.drawn_bounds();
    cue.states = declared.focus.drawn_state_set();
    cue.corner_radius.set(0.0);
    cue.role = PartRole::focus;
    cue.key.set(PartKey{"focus", {}, {}});
    paint_part(painter, *this, cue);
    // The text's ground: a flat button with no face of its own shows its
    // parent's ground, so its content takes the ink chosen for that ground,
    // the panel family's, not the raised button's, which a theme may tie to
    // a coloured key top. The theme derives the panel's ink to meet the
    // owner's contrast targets (perception.cpp, comfortable_text_on): the
    // WCAG 4.5:1 floor; dark text on a light ground aiming at about 7:1;
    // light text on a dark ground no brighter than #82b361; the switch
    // between them at ground luminance 0.179.
    const bool own_ground = own_face != nullptr || (authored && (*override_style).face_light.alpha != 0U);
    const ControlVisualRole ink_family = own_ground ? ControlVisualRole::button : ControlVisualRole::panel;
    ButtonContentInk content_ink;
    content_ink.family = ink_family;
    content_ink.states = states;
    if ((own_ink != nullptr) || authored) {
        content_ink.authored.set(ink);
    }
    // A flat button draws no face to light; its content and mark still
    // take the layer's state.
    const FaceLayer layer = face_layer();
    if (layer.state.present()) {
        content_ink.states.insert(*layer.state.value());
    }
    paint_leading_mark(painter, bounds, layer.leading_mark, false, ink_family, content_ink.states, Point{});
    const std::string display = display_text();
    paint_button_content(painter, declared.icon, declared.label, display, content_ink, false);
}

const ControlVisualRecipe& ButtonBase::resolve_visual_recipe(
    ControlVisualRole role, ControlVisualContext context) const noexcept {
    if (visual_recipes_override_ && !context.high_contrast) {
        return (*visual_recipes_override_).resolve(context.surface);
    }
    return product::floor_recipe(*this, role, context);
}

Insets ButtonBase::resolved_visual_outsets(
    ControlVisualRole role, ControlVisualContext context) const noexcept {
    const ControlVisualRecipe& recipe = resolve_visual_recipe(role, context);
    const Rect arranged = committed_arranged_bounds();
    Insets result = connected_surface_visual_outsets(
        recipe.material, connection_topology_, Size{arranged.width, arranged.height});
    // A default action can cast further than an ordinary button.
    // Include its authored face in the paint and damage extents. Keep
    // joined faces and program-owned recipes on their own paint path.
    if (context.defaulted && !context.high_contrast && !visual_recipes_override_ &&
        connection_topology_.absent() && !arranged.empty()) {
        try {
            PartPaint face{};
            face.role = PartRole::face;
            face.family = role;
            face.bounds = Rect{0.0, 0.0, arranged.width, arranged.height};
            face.states = button_anatomy_states();
            face.states.insert(AnatomyState::preselect);
            if (context.selected) {
                face.states.insert(AnatomyState::selected);
            }
            face.key.set(PartKey{"face", {}, {}});
            const ThemeEngine::PartPlan plan = product::part_plan(*this, face);
            if (plan.drawing == ThemeEngine::PartDrawing::primitive && plan.resolution.materials_authored) {
                const Size size{arranged.width, arranged.height};
                SurfaceMaterial material{};
                assemble_material(recipe.material, plan.resolution.materials, size, material);
                result = surface_material_visual_outsets(material, size);
            }
        } catch (const std::exception& error) {
            detail::fail_fast("button.default_outsets", error.what());
        }
    }
    // The authored outline's room outside the box, only where the button
    // paints that outline itself: where its window draws the focus ring,
    // the outline stands down (paint_theme_cues), and room kept for it
    // would make focus damage the neighbours under the window's ring.
    double cue_extent = 0.0;
    if (context.focused && recipe.authored_focus_outline &&
        recipe.focus_width > 0.0 && !window_draws_focus_ring(*this)) {
        cue_extent = std::max(0.0, recipe.focus_offset + recipe.focus_width);
    }
    result.left = std::max(
        0.0, std::max(result.left, cue_extent) - recipe.visual_offset.x);
    result.top = std::max(
        0.0, std::max(result.top, cue_extent) - recipe.visual_offset.y);
    result.right = std::max(
        0.0, std::max(result.right, cue_extent) + recipe.visual_offset.x);
    result.bottom = std::max(
        0.0, std::max(result.bottom, cue_extent) + recipe.visual_offset.y);
    return result;
}

void ButtonBase::on_paint(Painter& painter, Rect) {
    paint_themed_button(painter, ControlVisualRole::button, false);
}

Insets ButtonBase::visual_outsets() const noexcept {
    const ControlVisualContext context = visual_context({.hovered = hovered_visual(), .pressed = pressed_visual(), .selected = false, .focused = focus_cue_visible(), .defaulted = false});
    return resolved_visual_outsets(ControlVisualRole::button, context);
}

// Hover is the framework's fact (hovered_visual), whose change the root
// itself marks as a state mark (SurfaceRoot::mark_states, decided at the settle): the
// handlers mark nothing (stage B, SB-9).
void ButtonBase::on_mouse_enter() {
    Control::on_mouse_enter();
}

void ButtonBase::on_mouse_leave() {
    Control::on_mouse_leave();
}

void ButtonBase::on_mouse_down(MouseEventArgs& arguments) {
    if (arguments.button == PointerButton::primary) {
        pointer_engaged_ = true;
        pointer_pressed_ = true;
        // Press is a state-only change (stage C, 2.6): the pressed state is
        // all the routines read of it.
        invalidate_states();
        arguments.handled = true;
    }
    Control::on_mouse_down(arguments);
}

void ButtonBase::on_mouse_move(MouseEventArgs& arguments) {
    if (pointer_engaged_) {
        const bool inside = absolute_bounds().contains(arguments.window_position);
        if (pointer_pressed_ != inside) {
            pointer_pressed_ = inside;
            invalidate_states();
        }
        arguments.handled = true;
    }
    Control::on_mouse_move(arguments);
}

void ButtonBase::on_mouse_up(MouseEventArgs& arguments) {
    if (arguments.button == PointerButton::primary && pointer_engaged_) {
        pointer_engaged_ = false;
        pointer_pressed_ = false;
        invalidate_states();
        arguments.handled = true;
    }
    Control::on_mouse_up(arguments);
}

void ButtonBase::on_key_down(KeyEventArgs& arguments) {
    Control::on_key_down(arguments);
    if (!arguments.handled) {
        activation_key_down(arguments);
    }
}

void ButtonBase::on_key_up(KeyEventArgs& arguments) {
    Control::on_key_up(arguments);
    if (!arguments.handled && !arguments.released_by_deactivation) {
        activation_key_up(arguments);
    }
}

void ButtonBase::activation_key_down(KeyEventArgs& arguments) {
    const bool activation_key = arguments.physical_key == PhysicalKey::space ||
                                arguments.physical_key == PhysicalKey::enter;
    if (!activation_key || arguments.repeat || keyboard_pressed_) {
        return;
    }
    keyboard_key_ = arguments.physical_key;
    keyboard_pressed_ = true;
    invalidate_states();
    arguments.handled = true;
}

// keyboard_key_ holds Space or Enter while pressed, so the release of that
// key is an activation key's.
void ButtonBase::activation_key_up(KeyEventArgs& arguments) {
    if (!keyboard_pressed_ || keyboard_key_ != arguments.physical_key) {
        return;
    }
    keyboard_key_ = 0;
    keyboard_pressed_ = false;
    invalidate_states();
    arguments.handled = true;
    detail::call_out_last_to(&ButtonBase::on_activate, *this);
}

bool ButtonBase::mnemonic_matches(char32_t character) const noexcept {
    return use_mnemonic.read() && is_mnemonic(character, text.read());
}

bool ButtonBase::process_mnemonic_self(char32_t character) {
    if (!mnemonic_matches(character)) {
        return false;
    }
    // WinForms treats a recognized mnemonic as owned even when validation
    // prevents the resulting command from firing.
    static_cast<void>(perform_click());
    return true;
}

void ButtonBase::on_focus_changed(bool focused) {
    // Focus is the framework's fact (focused_visual), whose paint the root
    // marks or follows after this handler (stage B, SB-9). Losing focus
    // ends a keyboard press, which is the button's own state: a state-only
    // mark (stage C, 2.6).
    bool released = false;
    if (!focused) {
        released = keyboard_pressed_;
        keyboard_key_ = 0;
        keyboard_pressed_ = false;
    }
    invalidate(Dirty::semantics);
    if (released && is_alive()) {
        invalidate_states();
    }
}

void ButtonBase::on_activate() {
    gui_forms::detail::call_out_last(clicked_, *this);
}

SemanticDescriptor ButtonBase::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::button;
    descriptor.name = accessible_name.read().empty() ? display_text() : accessible_name.read();
    descriptor.description = accessible_description.read();
    if (use_mnemonic.read()) {
        descriptor.access_key = mnemonic_access_key(text.read());
    }
    descriptor.actions = {SemanticAction::focus, SemanticAction::press};
    if (visual_status() == ControlVisualStatus::pending) {
        descriptor.states |= SemanticState::busy;
    } else if (visual_status() == ControlVisualStatus::invalid) {
        descriptor.states |= SemanticState::invalid;
    } else {
        // A normal status publishes no state.
    }
    const bool* expanded = expanded_state.read().value();
    if (expanded != nullptr) {
        if (*expanded) {
            descriptor.states |= SemanticState::expanded;
        }
        descriptor.actions.push_back(*expanded ? SemanticAction::collapse : SemanticAction::expand);
    }
    descriptor.exposed = true;
    return descriptor;
}

bool ButtonBase::on_semantic_action(SemanticAction action, std::string_view value) {
    if (action == SemanticAction::press) {
        return perform_click();
    }
    const bool* expanded = expanded_state.read().value();
    if (expanded != nullptr &&
        ((action == SemanticAction::expand && !*expanded) || (action == SemanticAction::collapse && *expanded))) {
        detail::call_out_last_to(&ButtonBase::on_activate, *this);
        return true;
    }
    return Control::on_semantic_action(action, value);
}

namespace {

// The events ButtonBase adds to those of Control, in declaration order.
constexpr stx::Array<InteractionDeclaration, 3> button_base_interactions{{
    {.name = "expanded_changed", .payload = "stxlib::Optional<bool>", .mutable_payload = false},
    {.name = "clicked", .payload = "ButtonBase", .mutable_payload = true},
    {.name = "text_changed", .payload = "std::string", .mutable_payload = false},
}};

} // namespace

void ButtonBase::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), button_base_interactions.begin(), button_base_interactions.end());
}

// property_codemod begin ButtonBase (tools/property_families/button_base.json; generated, do not edit)

namespace {

constexpr PropertySpec button_base_text_spec{
    .name = "text",
    .kind = BindingValueKind::text,
    .category = "Appearance",
    .description = "Text displayed by the button.",
    .default_value = PropertyDefault::text(""),
    .effects = invalidation::text_content,
    .operations = {true, true, false, true},
    .assignable_member = true,
};

constexpr PropertySpec button_base_text_alignment_spec{
    .name = "text_alignment",
    .kind = BindingValueKind::enumeration,
    .category = "Appearance",
    .description = "Where the text sits in the content area.",
    .effects = Dirty::paint | Dirty::semantics,
    .enumeration = content_alignment_enum,
    .bindable = false,
    .assignable_member = true,
};

// button_base_font's default, which has no literal form.
BindingValue button_base_font_default() {
    BindingValue value = BindingValue{FontSpec{FontRole::control, 12.0, 400, false, 0.24}};
    return value;
}

constexpr PropertySpec button_base_font_spec{
    .name = "font",
    .kind = BindingValueKind::font,
    .category = "Appearance",
    .description = "Font used for button measurement and painting.",
    .default_value = PropertyDefault::made(&button_base_font_default),
    .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec button_base_content_padding_spec{
    .name = "content_padding",
    .kind = BindingValueKind::insets,
    .category = "Layout",
    .description = "Insets between the button frame and its image/text content.",
    .default_value = PropertyDefault::insets(Insets{6.0, 4.0, 6.0, 4.0}),
    .effects = Dirty::measure | Dirty::paint,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec button_base_image_spec{
    .name = "image",
    .kind = BindingValueKind::image,
    .category = "Appearance",
    .description = "Direct generational image resource for button content.",
    .default_value = PropertyDefault::image(ImageId{}),
    .effects = Dirty::measure | Dirty::paint | Dirty::semantics,
    .operations = {true, true, true, false},
    .bindable = false,
    .assignable_member = true,
};

} // namespace

PropertyType PropertyValueTraits<ContentAlignment>::type() {
    return PropertyType{BindingValueKind::enumeration, false, content_alignment_enum()};
}

BindingValue PropertyValueTraits<ContentAlignment>::to_binding(ContentAlignment value) {
    BindingValue general = enumeration_value_to_binding(value, content_alignment_enum());
    return general;
}

ContentAlignment PropertyValueTraits<ContentAlignment>::from_binding(const BindingValue& value) {
    const ContentAlignment typed = enumeration_value_from_binding<ContentAlignment>(value);
    return typed;
}

const std::array<PropertyEntry, ButtonBase::button_base_property_count>& ButtonBase::button_base_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 5U> own{{
        {"text", &describe_property<button_base_text_spec>,
         &read_cell_entry<ButtonBase, decltype(&ButtonBase::text), &ButtonBase::text>,
         &write_cell_entry<ButtonBase, decltype(&ButtonBase::text), &ButtonBase::text>,
         nullptr, nullptr, nullptr,
         &connect_event_entry<ButtonBase, decltype(&ButtonBase::text_changed_), &ButtonBase::text_changed_>},
        {"text_alignment", &describe_property<button_base_text_alignment_spec>,
         &read_cell_entry<ButtonBase, decltype(&ButtonBase::text_alignment), &ButtonBase::text_alignment>,
         &write_cell_entry<ButtonBase, decltype(&ButtonBase::text_alignment), &ButtonBase::text_alignment>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"font", &describe_property<button_base_font_spec>,
         &read_cell_entry<ButtonBase, decltype(&ButtonBase::font), &ButtonBase::font>,
         &write_cell_entry<ButtonBase, decltype(&ButtonBase::font), &ButtonBase::font>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"content_padding", &describe_property<button_base_content_padding_spec>,
         &read_cell_entry<ButtonBase, decltype(&ButtonBase::content_padding), &ButtonBase::content_padding>,
         &write_cell_entry<ButtonBase, decltype(&ButtonBase::content_padding), &ButtonBase::content_padding>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"image", &describe_property<button_base_image_spec>,
         &read_cell_entry<ButtonBase, decltype(&ButtonBase::image), &ButtonBase::image>,
         &write_cell_entry<ButtonBase, decltype(&ButtonBase::image), &ButtonBase::image>,
         &reset_member_entry<ButtonBase, decltype(&ButtonBase::clear_image), &ButtonBase::clear_image>, &should_serialize_member_entry<ButtonBase, decltype(&ButtonBase::should_serialize_image), &ButtonBase::should_serialize_image>, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "ButtonBase's property table names a property twice");
    static const std::array<PropertyEntry, button_base_property_count> entries =
        join_property_tables(Control::control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> ButtonBase::property_table() const noexcept {
    const std::array<PropertyEntry, button_base_property_count>& entries = button_base_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void ButtonBase::prepare_write(const decltype(text)&, std::string&) {
    require_mutable();
}

void ButtonBase::written(const decltype(text)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    on_text_changed();
}

void ButtonBase::on_text_changed() {
    publish_change(text_changed_, text.read());
}

void ButtonBase::prepare_write(const decltype(text_alignment)&, ContentAlignment& incoming) {
    require_mutable();
    if (!valid_content_alignment(incoming)) {
        throw std::invalid_argument("invalid Button text alignment");
    }
}

void ButtonBase::written(const decltype(text_alignment)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

void ButtonBase::prepare_write(const decltype(font)&, FontSpec& incoming) {
    require_mutable();
    if (!valid_font_spec(incoming)) {
        throw std::invalid_argument("Button font specification is invalid");
    }
    set_font_from_code(true);
}

void ButtonBase::written(const decltype(font)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    on_font_changed();
}

void ButtonBase::on_font_changed() {}

void ButtonBase::prepare_write(const decltype(content_padding)&, Insets& incoming) {
    require_mutable();
    const double sides[] = {incoming.left, incoming.top, incoming.right, incoming.bottom};
    for (const double side : sides) {
        if (!std::isfinite(side) || side < 0.0 || side > 128.0) {
            throw std::invalid_argument("Button content padding must be finite and between zero and 128");
        }
    }
}

void ButtonBase::written(const decltype(content_padding)&) {
    invalidate(Dirty::measure | Dirty::paint);
}

void ButtonBase::prepare_write(const decltype(text_line_spacing)&, double& incoming) {
    require_mutable();
    if (!ic::admits_text_line_spacing(incoming)) {
        throw std::invalid_argument("Button text line spacing must be finite and between 0.75 and 3.0");
    }
}

void ButtonBase::written(const decltype(text_line_spacing)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

void ButtonBase::prepare_write(const decltype(image_alignment)&, ContentAlignment& incoming) {
    require_mutable();
    if (!valid_content_alignment(incoming)) {
        throw std::invalid_argument("invalid Button image alignment");
    }
}

void ButtonBase::written(const decltype(image_alignment)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

void ButtonBase::prepare_write(const decltype(text_image_relation)&, TextImageRelation& incoming) {
    require_mutable();
    if (!valid_text_image_relation(incoming)) {
        throw std::invalid_argument("invalid Button text/image relation");
    }
}

void ButtonBase::written(const decltype(text_image_relation)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

void ButtonBase::prepare_write(const decltype(image_gap)&, double& incoming) {
    require_mutable();
    if (!ic::admits_image_gap(incoming)) {
        throw std::invalid_argument("Button image gap must be finite and between zero and 64");
    }
}

void ButtonBase::written(const decltype(image_gap)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

void ButtonBase::prepare_write(const decltype(use_mnemonic)&, bool&) {
    require_mutable();
}

void ButtonBase::written(const decltype(use_mnemonic)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
}

void ButtonBase::prepare_write(const decltype(expanded_state)&, stxlib::Optional<bool>&) {
    require_mutable();
}

void ButtonBase::written(const decltype(expanded_state)&) {
    invalidate(Dirty::paint | Dirty::semantics);
    publish_change(expanded_changed_, expanded_state.read());
}

// property_codemod end ButtonBase

bool ButtonBase::clicks_primary_button_only() const noexcept {
    return true;
}

} // namespace gui_forms
