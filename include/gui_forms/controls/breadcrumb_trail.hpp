#pragma once

#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/controls/breadcrumb_trail_values.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "gui_forms/controls/breadcrumb_trail_capabilities.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <stxlib/optional.hpp>

namespace gui_forms {

// One retained location instrument. Logical segments are virtual semantic
// children; the exact-path TextBox is the sole retained child and occupies the
// same row only while editing.
class GUI_FORMS_API BreadcrumbTrail final : public Panel, public BreadcrumbTrailCapabilities<BreadcrumbTrail> {
public:
    static constexpr bool initialize_tree_after_construction = true;

    explicit BreadcrumbTrail(StableId stable_id,
                             std::string editor_stable_id = {});
    void initialize_control_tree();

    [[nodiscard]] BorrowedSpan<BreadcrumbSegment> segments() const& noexcept { return detail::lend_view(segments_); }
    BorrowedSpan<BreadcrumbSegment> segments() const&& = delete;
    void set_segments(std::vector<BreadcrumbSegment> segments);
    [[nodiscard]] BorrowedSpan<std::string> hidden_segment_ids() const& noexcept {
        return detail::lend_view(hidden_segment_ids_);
    }
    BorrowedSpan<std::string> hidden_segment_ids() const&& = delete;

    void begin_edit(std::string text, bool select_all = true);
    [[nodiscard]] std::shared_ptr<TextBox> editor() const noexcept {
        return editor_;
    }
    [[nodiscard]] std::string_view overflow_stable_id() const& noexcept {
        return overflow_stable_id_;
    }
    std::string_view overflow_stable_id() const&& = delete;
    [[nodiscard]] std::string_view edit_stable_id() const& noexcept {
        return edit_stable_id_;
    }
    std::string_view edit_stable_id() const&& = delete;

    [[nodiscard]] Event<const std::string&>& segment_activated() noexcept {
        return segment_activated_;
    }
    [[nodiscard]] Event<>& overflow_activated() noexcept {
        return overflow_activated_;
    }
    [[nodiscard]] Event<const std::string&>& edit_committed() noexcept {
        return edit_committed_;
    }
    [[nodiscard]] Event<const std::string&>& edit_started() noexcept {
        return edit_started_;
    }
    [[nodiscard]] Event<>& edit_cancelled() noexcept {
        return edit_cancelled_;
    }
    [[nodiscard]] Event<>& edit_completion_requested() noexcept {
        return edit_completion_requested_;
    }

    void arrange(Rect final_bounds) override;
    void on_paint(Painter& painter, Rect local_damage) override;
    void on_key_preview(KeyEvent& event) override;
    void on_focus_changed(bool focused) override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    [[nodiscard]] std::vector<SemanticNode> semantic_virtual_children() const override;
    bool on_semantic_child_action(std::string_view stable_id,
                                  SemanticAction action,
                                  std::string_view value) override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    [[nodiscard]] std::size_t realized_item_count() const override;
    [[nodiscard]] std::string realized_item_stable_id(std::size_t item) const override;
    [[nodiscard]] AnatomyStateSet realized_item_anatomy_states(
        std::size_t item) const override;
    // The parts it publishes, as dot members.
    struct GUI_FORMS_API Parts final {
        ScrollableControl::Parts scrollable;
        PartGeometry face;
        PartGeometry edge;
    };
    [[nodiscard]] Parts parts() const;
    // The parts of one realized item, as dot members.
    struct GUI_FORMS_API ItemParts final {
        PartGeometry segment;
        PartGeometry segment_label;
        PartGeometry segment_cap;
        PartGeometry segment_focus;
    };
    // The states of one realized item, as dot members.
    struct GUI_FORMS_API ItemStates final {
        bool hot{};
        bool current{};
        bool disabled{};
    };
    // One realized item, a value record, not a control: its index, its semantic
    // node's stable ID, its parts and its states.
    struct GUI_FORMS_API Item final {
        std::size_t index{};
        std::string stable_id;
        ItemParts parts;
        ItemStates states;
    };
    // The items currently realized, in paint order.
    [[nodiscard]] std::vector<Item> realized_items() const;

protected:
    void on_key_down(KeyEventArgs& arguments) override;

    void on_mouse_down(MouseEventArgs& arguments) override;
    void on_mouse_up(MouseEventArgs& arguments) override;
    void on_mouse_move(MouseEventArgs& arguments) override;
    void on_mouse_leave() override;

    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;
    void publish_realized_item_geometry(std::size_t item,
                                        std::span<PartGeometry> geometry) const override;

private:
    // Throws std::out_of_range for an item past realized_item_count().
    void require_realized_item(std::size_t item) const;
    // The part declaration of realized item `item` (in range): what
    // publish_realized_item_geometry publishes, with the rectangles and
    // states either paint path (on_paint, paint_raised) draws its parts at
    // as drawn facts.
    [[nodiscard]] ItemParts item_parts(std::size_t item) const;
    enum class VisibleKind : std::uint8_t { segment, overflow, edit };
    struct VisibleItem final {
        VisibleKind kind{VisibleKind::segment};
        std::size_t segment_index{};
        Rect bounds{};
    };
    // Everything visible_items_ depends on besides the segments, the font
    // and the appearance, whose setters lay out again themselves. arrange
    // keeps the items when the key is unchanged.
    struct ArrangeKey final {
        double width{-1.0};
        double height{-1.0};
        FontSpec font{};
        const TextMetricsProvider* provider{};
        // The provider's measurement_identity (its faces changed).
        std::uint64_t measurement{};
        bool right_to_left{};

        friend bool operator==(const ArrangeKey& left, const ArrangeKey& right) noexcept {
            return left.width == right.width && left.height == right.height && left.font == right.font &&
                   left.provider == right.provider && left.measurement == right.measurement &&
                   left.right_to_left == right.right_to_left;
        }
    };

    struct EditorCommitCallback final {
        std::weak_ptr<BreadcrumbTrail> target{};
        void operator()(const std::string& text) const;
    };
    struct EditorCancelCallback final {
        std::weak_ptr<BreadcrumbTrail> target{};
        void operator()() const;
    };

    void editor_committed(std::string text);
    void editor_cancelled();
    // Lays the trail out in width x height and records the key it used.
    void rebuild_layout(double width, double height);
    [[nodiscard]] ArrangeKey current_key(double width, double height) const;
    [[nodiscard]] double natural_width(const BreadcrumbSegment& segment) const;
    [[nodiscard]] stxlib::Optional<std::size_t> segment_index(
        std::string_view stable_id) const noexcept;
    [[nodiscard]] stxlib::Optional<std::size_t> visible_index_at(Point absolute) const noexcept;
    // Whether `held` (the hovered or pressed visible item) holds `index`.
    [[nodiscard]] static bool holds(const stxlib::Optional<std::size_t>& held, std::size_t index) noexcept;
    [[nodiscard]] std::string_view visible_stable_id(const VisibleItem& item) const noexcept GUI_FORMS_LIFETIMEBOUND;
    void activate_visible(std::size_t index);
    void normalize_active();
    void paint_raised(Painter& painter);
    [[nodiscard]] double raised_point(Rect bounds) const noexcept;
    [[nodiscard]] bool raised_face_contains(Rect bounds, Point local) const noexcept;

    detail::LendingVector<BreadcrumbSegment> segments_{};
    std::vector<VisibleItem> visible_items_{};
    ArrangeKey layout_key_{};
    detail::LendingVector<std::string> hidden_segment_ids_{};
    std::string editor_stable_id_{};
    std::string overflow_stable_id_{};
    std::string edit_stable_id_{};
    std::string active_id_{};
    std::shared_ptr<TextBox> editor_{};
    SubscriptionToken editor_commit_{};
    SubscriptionToken editor_cancel_{};
    stxlib::Optional<std::size_t> hovered_visible_{};
    stxlib::Optional<std::size_t> pressed_visible_{};
    bool focused_{};
    Event<const std::string&> segment_activated_{};
    Event<> overflow_activated_{};
    Event<const std::string&> edit_committed_{};
    Event<const std::string&> edit_started_{};
    Event<> edit_cancelled_{};
    Event<> edit_completion_requested_{};

    static constexpr double edge_overlap_ = 9.0;
    static constexpr double edit_width_ = 30.0;
    // property_codemod begin BreadcrumbTrail (tools/property_families/breadcrumb_trail.json; generated, do not edit)
protected:
    // on_<property>_changed runs after a changed write's store and touch and
    // raises the property's change event, if it has one; otherwise it does
    // nothing (the class is final: nothing overrides it in C++). Only the
    // properties with a Windows Forms On<Property>Changed have one.
    void on_font_changed();

private:
    friend struct FontCapability<BreadcrumbTrail>;
    friend struct BreadcrumbTrailAppearanceCapability<BreadcrumbTrail>;
    friend struct BreadcrumbTrailActiveIdCapability<BreadcrumbTrail>;
    friend struct BreadcrumbTrailEditingCapability<BreadcrumbTrail>;
    friend struct BreadcrumbTrailTabCompletionAvailableCapability<BreadcrumbTrail>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(font)& cell, FontSpec& incoming);
    void written(const decltype(font)& cell);
    void prepare_write(const decltype(appearance)& cell, BreadcrumbAppearance& incoming);
    void written(const decltype(appearance)& cell);
    void write_view(const decltype(active_id)& cell, std::string incoming);
    [[nodiscard]] std::string read_view(const decltype(active_id)& cell) const;
    void prepare_write(const decltype(editing)& cell, bool& incoming);
    void written(const decltype(editing)& cell);
    void prepare_write(const decltype(tab_completion_available)& cell, bool& incoming);
    void written(const decltype(tab_completion_available)& cell);
    // property_codemod end BreadcrumbTrail
};

} // namespace gui_forms
