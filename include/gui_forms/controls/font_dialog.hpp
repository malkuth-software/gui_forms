#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/controls/panel.hpp"
#include "gui_forms/controls/dialog_presentation.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/window/native_popup/native_popup.hpp"
#include "gui_forms/controls/font_dialog_capabilities.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

class Button;
class ButtonBase;
class Label;
class ListBox;
class NumericUpDown;
struct ListSelectionChange;

// One face GUI.Forms bundles for a FontRole, as every host registers it:
// its family name, what the role is for, and whether it has italic faces.
// Every face has regular (400) and bold (700) weights. The Noto faces are
// fallbacks for scripts and emoji, not choices, and are not listed.
struct GUI_FORMS_API BundledFontFace final {
    FontRole role{FontRole::control};
    std::string_view family{};
    std::string_view use{};
    bool italic{};
};

// The bundled faces a FontDialog offers, in its list order.
[[nodiscard]] GUI_FORMS_API std::span<const BundledFontFace> bundled_font_faces() noexcept;

// How a FontDialog closed, and the font it holds then.
struct GUI_FORMS_API FontDialogResult final {
    DialogResult result{DialogResult::none};
    FontSpec font{};
};

// A font dialog (Windows Forms' FontDialog) over GUI.Forms' bundled faces.
// GUI.Forms never uses arbitrary host fonts, so the dialog chooses a FontRole
// (Portsmouth Rapids for controls, Carlito for content, Cousine for
// monospace), a style the face has (bold; italic where the face has italics)
// and a size, shows a preview, and returns a FontSpec.
//
// It is an in-window dialog built from GUI.Forms controls: show() opens it
// as an owned overlay over its owner's window, centered, with the focus held
// inside it until it closes; it may also be placed in a layout directly.
// There is no modal loop: show() returns at once and closed reports the
// result. OK takes the selection as font() and closes; Cancel closes and
// keeps font(); Apply takes the selection as font() and raises apply.
class GUI_FORMS_API FontDialog final : public Panel, public FontDialogCapabilities<FontDialog> {
public:
    static constexpr bool initialize_tree_after_construction = true;
    explicit FontDialog(StableId stable_id);
    ~FontDialog() override;
    void initialize_control_tree();

    // The font the dialog's controls show now. Its weight is 400 or 700,
    // italic only for a face with italics, and its size within the range.
    [[nodiscard]] FontSpec selection() const noexcept { return selection_; }
    // The sizes offered, in logical units; a reversed or non-positive range
    // throws std::invalid_argument. The selection is clamped into it.
    [[nodiscard]] double minimum_size() const noexcept { return minimum_size_; }
    [[nodiscard]] double maximum_size() const noexcept { return maximum_size_; }
    void set_size_range(double minimum, double maximum);

    // Opens the dialog over `owner`'s window. Returns false when the owner is
    // not attached or the dialog already has a parent; true when it is open.
    bool show(const Control::Ptr& owner);
    // How show() presents the dialog (DialogSurface; an overlay by default).
    // With native_popup it opens in a native popup window owned by the
    // owner's window, centered over its client area, when the run can open
    // one; the transparent layer that holds the owner's input stays in the
    // owner's window. Takes effect at the next show().
    [[nodiscard]] DialogSurface surface() const noexcept { return surface_; }
    void set_surface(DialogSurface surface) noexcept { surface_ = surface; }
    // Where the open dialog went: native while it is in a popup window, else
    // overlay (or none when it is not open).
    [[nodiscard]] NativePopupSurface presented_surface() const noexcept;
    // Closes the dialog with `result` (OK takes the selection as font()) and
    // raises closed. Nothing happens when it is not open.
    void close(DialogResult result);
    [[nodiscard]] bool is_open() const noexcept { return presentation_.shown(); }

    // Raised by Apply, with the new font().
    [[nodiscard]] Event<const FontSpec&>& apply() noexcept { return apply_; }
    // Raised after the dialog closes: by OK, Cancel, Escape, close() or the
    // owner going away (cancel).
    [[nodiscard]] Event<const FontDialogResult&>& closed() noexcept { return closed_; }

    // While open: its preferred size, the default layout scaled by the text
    // scale or what its captions, lists and buttons measure, whichever is
    // larger, never more than `available`. Embedded, Panel's.
    [[nodiscard]] Size measure(Size available) override;
    void arrange(Rect final_bounds) override;
    // Min- and max-content: the dialog's own preferred size (its columns,
    // captions and buttons at the text scale), the least it lays out at.
    [[nodiscard]] Size measure_intrinsic(const LayoutConstraint& constraint) override;
    void on_paint(Painter& painter, Rect local_damage) override;
    void on_key_preview(KeyEvent& event) override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    // The focus action moves focus to the font list, the dialog's first
    // field; the dialog itself is not focusable.
    bool on_semantic_action(SemanticAction action, std::string_view value) override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    // The parts it publishes, as dot members; its states are Control's.
    struct GUI_FORMS_API Parts final {
        ScrollableControl::Parts scrollable;
        PartGeometry face;
        PartGeometry title;
        PartGeometry preview_well;
        PartGeometry preview_text;
    };
    [[nodiscard]] Parts parts() const;

    // The dialog's controls, for reading and for tests.
    [[nodiscard]] std::shared_ptr<ListBox> face_list() const noexcept { return face_list_; }
    [[nodiscard]] std::shared_ptr<ListBox> style_list() const noexcept { return style_list_; }
    [[nodiscard]] std::shared_ptr<NumericUpDown> size_box() const noexcept { return size_box_; }
    [[nodiscard]] std::shared_ptr<Button> ok_button() const noexcept { return ok_button_; }
    [[nodiscard]] std::shared_ptr<Button> cancel_button() const noexcept { return cancel_button_; }
    [[nodiscard]] std::shared_ptr<Button> apply_button() const noexcept { return apply_button_; }

protected:
    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;

private:
    // The styles of the style list, in its order.
    enum class FontStyle : std::uint8_t { regular, bold, italic, bold_italic };
    // The name the style list shows for `style`.
    [[nodiscard]] static std::string_view style_name(FontStyle style) noexcept;

    // Where every child and painted part sits at `width`, and the size the
    // dialog wants: the columns, captions and buttons are measured with the
    // children's own fonts at the window's text scale, never narrower or
    // shorter than the default layout scaled by the text scale; the font
    // column takes any width beyond what the columns need.
    struct DialogLayout final {
        Rect title{};
        Rect face_caption{};
        Rect style_caption{};
        Rect size_caption{};
        Rect face_list{};
        Rect style_list{};
        Rect size_box{};
        Rect preview_well{};
        Rect ok{};
        Rect cancel{};
        // Empty while Apply is hidden.
        Rect apply{};
        Size preferred{};
    };
    [[nodiscard]] DialogLayout dialog_layout(double width) const;
    // The layout of the last arrange, which painting and the published
    // parts read.
    DialogLayout arranged_{};
    // The client size last asked of the native popup (its opening bounds,
    // then each resize arrange asked for), so a layout asks once per change.
    Size popup_requested_{};
    [[nodiscard]] Parts dialog_parts() const;
    // Shows the selection in the controls.
    void show_selection();
    void fill_styles();
    [[nodiscard]] std::size_t face_index(FontRole role) const noexcept;
    [[nodiscard]] FontSpec normalized(FontSpec requested) const noexcept;
    void on_face_selected(const ListSelectionChange& change);
    void on_style_selected(const ListSelectionChange& change);
    void on_size_changed(double size);
    void on_ok(ButtonBase& button);
    void on_cancel(ButtonBase& button);
    void on_apply(ButtonBase& button);
    void on_overlay_revoked();
    // Leaves the presentation closed at once, then dismantles what it held:
    // ends the focus scope, takes the dialog out of its layer (and popup
    // root) and releases them.
    void release_overlay(FocusScopeCloseReason reason);
    void abandon_show() noexcept;

    FontSpec font_{FontRole::content, 9.0, 400, false};
    FontSpec selection_{FontRole::content, 9.0, 400, false};
    double minimum_size_{8.0};
    double maximum_size_{72.0};
    bool synchronizing_{};
    std::shared_ptr<Label> face_caption_;
    std::shared_ptr<Label> style_caption_;
    std::shared_ptr<Label> size_caption_;
    std::shared_ptr<ListBox> face_list_;
    std::shared_ptr<ListBox> style_list_;
    std::shared_ptr<NumericUpDown> size_box_;
    std::shared_ptr<Button> ok_button_;
    std::shared_ptr<Button> cancel_button_;
    std::shared_ptr<Button> apply_button_;
    // The styles the style list shows for the selected face.
    std::vector<FontStyle> styles_;
    DialogSurface surface_{DialogSurface::overlay};
    // Closed, or open over the owner's window: as an overlay in its layer,
    // or in a native popup window (DialogSurface::native_popup) whose root
    // holds the dialog, so closing detaches the dialog at once even though
    // the window itself is released later. The layer, its lease, the
    // revocation subscription and the focus scope live in the state.
    DialogPresentation presentation_{};
    // Moves the dialog, in `owner_half`'s layer, into a native popup window
    // at `bounds`. Returns the native presentation, or the overlay one (the
    // dialog back in the layer) when the run cannot open a popup window.
    [[nodiscard]] DialogPresentation present_natively(Window& host, const Control::Ptr& owner, Rect bounds,
                                                      PresentationLayer owner_half);
    SubscriptionToken face_token_;
    SubscriptionToken style_token_;
    SubscriptionToken size_token_;
    SubscriptionToken ok_token_;
    SubscriptionToken cancel_token_;
    SubscriptionToken apply_token_;
    Event<const FontSpec&> apply_;
    Event<const FontDialogResult&> closed_;
    // property_codemod begin FontDialog (tools/property_families/font_dialog.json; generated, do not edit)
private:
    friend struct FontDialogFontCapability<FontDialog>;
    friend struct FontDialogShowApplyCapability<FontDialog>;
    friend struct FontDialogPreviewTextCapability<FontDialog>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void write_view(const decltype(font)& cell, FontSpec incoming);
    [[nodiscard]] FontSpec read_view(const decltype(font)& cell) const;
    void prepare_write(const decltype(show_apply)& cell, bool& incoming);
    void written(const decltype(show_apply)& cell);
    void prepare_write(const decltype(preview_text)& cell, std::string& incoming);
    void written(const decltype(preview_text)& cell);
    // property_codemod end FontDialog
};

} // namespace gui_forms
