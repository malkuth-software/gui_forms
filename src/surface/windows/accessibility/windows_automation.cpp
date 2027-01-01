#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "windows_automation.hpp"
#include "../../../core/failure/fail_fast.hpp"

#include "windows_text_automation.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <new>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

// UI Automation providers (stage A).
//
// Objects: one UiaElement per element a client asks for. It names its node
// by SemanticElementId (the scope's and the node's runtime IDs; the client
// root is {0, 0}) and reads the window's current tree for every call
// (SemanticSource::snapshot reuses it only while the window is unchanged),
// so a client never sees a tree older than its call. The client root is the fragment
// root; its host provider is the window's, so UI Automation merges the
// window's own properties with these.
//
// Identity (interview GF017): a control's runtime ID is never reused, so an
// element of a disposed control resolves to nothing and answers
// UIA_E_ELEMENTNOTAVAILABLE, never another control's node. RuntimeId is
// UiaAppendRuntimeId followed by the scope's and the node's runtime IDs,
// each as two 32-bit halves, unique within the window; AutomationId is the
// node's stable ID (unique among its siblings, as UI Automation asks).
//
// Ownership: an element holds a shared reference to its window's
// SemanticSource and nothing else; COM reference counting ends its life.
// Arrays returned to UI Automation (SAFEARRAY) and BSTRs belong to the
// caller.
//
// Errors: E_INVALIDARG for a null out-parameter or a value out of range;
// UIA_E_ELEMENTNOTAVAILABLE when the window has gone or the node has left
// the tree; UIA_E_ELEMENTNOTENABLED for an action on a disabled node;
// UIA_E_INVALIDOPERATION when the node does not take the action or its
// control refuses it; E_OUTOFMEMORY when an allocation fails.

namespace gui_forms::host {

namespace {

const HRESULT element_not_available = static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
const HRESULT element_not_enabled = static_cast<HRESULT>(UIA_E_ELEMENTNOTENABLED);
const HRESULT invalid_operation = static_cast<HRESULT>(UIA_E_INVALIDOPERATION);

// The framework name clients see in FrameworkId.
constexpr const wchar_t* framework_id = L"GUI.Forms";

// The longest text a client may set through IValueProvider::SetValue, in
// UTF-16 code units.
constexpr std::size_t maximum_value_length = 1024U * 1024U;

// -- what a node offers ----------------------------------------------------

bool toggle_pattern(const SemanticNode& node) noexcept {
    if (checkable_role(node.role)) {
        return true;
    }
    if (node.role == SemanticRole::radio_button) {
        return false;
    }
    // A toggle button or a checkable menu item publishes checkable (12.13)
    // whether or not it is on; a node that publishes only checked (or
    // mixed) while it is on is offered the pattern while it is on.
    const bool can_check = has_semantic_state(node.states, SemanticState::checkable) ||
                           has_semantic_state(node.states, SemanticState::checked) ||
                           has_semantic_state(node.states, SemanticState::mixed);
    const bool toggles = can_check && semantic_has_action(node, SemanticAction::press);
    return toggles;
}

bool invoke_pattern(const SemanticNode& node) noexcept {
    const bool invokes = semantic_has_action(node, SemanticAction::press) &&
                         !toggle_pattern(node) && node.role != SemanticRole::radio_button;
    return invokes;
}

bool selection_item_pattern(const SemanticNode& node) noexcept {
    const bool item = node.role == SemanticRole::radio_button ||
                      semantic_has_action(node, SemanticAction::select);
    return item;
}

bool selection_pattern(const SemanticNode& node) noexcept {
    for (const SemanticNode& child : node.children) {
        if (selection_item_pattern(child)) {
            return true;
        }
    }
    return false;
}

bool range_value_pattern(const SemanticNode& node) noexcept {
    const bool range = node.numeric_value.present();
    return range;
}

bool value_pattern(const SemanticNode& node) noexcept {
    if (node.numeric_value.present()) {
        return false;
    }
    const bool value = semantic_has_action(node, SemanticAction::set_value) ||
                       semantic_role_fallback(node.role) == SemanticRole::text_box;
    return value;
}

// A table or tree grid publishes its size (12.13); a cell publishes its row
// and its column. A row or a header publishes one index only and is not a
// grid item.
bool grid_pattern(const SemanticNode& node) noexcept {
    const bool grid = node.row_count.present() && node.column_count.present();
    return grid;
}

bool grid_item_pattern(const SemanticNode& node) noexcept {
    const bool item = node.row_index.present() && node.column_index.present();
    return item;
}

// A grid whose cells have headers: a table, a tree grid or a property
// grid (TablePattern); its cells are table items (TableItemPattern).
bool table_pattern(const SemanticNode& node) noexcept {
    const SemanticRole role = node.role;
    const bool table = grid_pattern(node) &&
                       (role == SemanticRole::table || role == SemanticRole::tree_grid ||
                        role == SemanticRole::property_grid);
    return table;
}

bool expand_collapse_pattern(const SemanticNode& node) noexcept {
    const bool expands = semantic_has_action(node, SemanticAction::expand) ||
                         semantic_has_action(node, SemanticAction::collapse) ||
                         semantic_has_action(node, SemanticAction::show_menu);
    return expands;
}

bool supports_pattern(const SemanticNode& node, PATTERNID pattern) noexcept {
    switch (pattern) {
    case UIA_InvokePatternId: return invoke_pattern(node);
    case UIA_TogglePatternId: return toggle_pattern(node);
    case UIA_SelectionItemPatternId: return selection_item_pattern(node);
    case UIA_SelectionPatternId: return selection_pattern(node);
    case UIA_RangeValuePatternId: return range_value_pattern(node);
    case UIA_ValuePatternId: return value_pattern(node);
    case UIA_ExpandCollapsePatternId: return expand_collapse_pattern(node);
    case UIA_GridPatternId: return grid_pattern(node);
    case UIA_GridItemPatternId: return grid_item_pattern(node);
    case UIA_TablePatternId: return table_pattern(node);
    case UIA_TableItemPatternId: return grid_item_pattern(node);
    // Every node below the client can be scrolled into view; a node that
    // already shows stays where it is.
    case UIA_ScrollItemPatternId: return true;
    // A node that scrolls now (gui-study item 13).
    case UIA_ScrollPatternId: return semantic_node_scrolls(node) && semantic_has_action(node, SemanticAction::scroll);
    case UIA_TextPatternId:
    case UIA_TextPattern2Id: return text_pattern(node);
    default: return false;
    }
}

bool read_only_value(const SemanticNode& node) noexcept {
    const bool read_only = has_semantic_state(node.states, SemanticState::read_only) ||
                           !semantic_has_action(node, SemanticAction::set_value);
    return read_only;
}

bool selected_item(const SemanticNode& node) noexcept {
    if (node.role == SemanticRole::radio_button) {
        return has_semantic_state(node.states, SemanticState::checked);
    }
    return has_semantic_state(node.states, SemanticState::selected);
}

ToggleState toggle_state(const SemanticNode& node) noexcept {
    if (has_semantic_state(node.states, SemanticState::mixed)) {
        return ToggleState_Indeterminate;
    }
    if (has_semantic_state(node.states, SemanticState::checked)) {
        return ToggleState_On;
    }
    return ToggleState_Off;
}

ExpandCollapseState expand_collapse_state(const SemanticNode& node) noexcept {
    if (has_semantic_state(node.states, SemanticState::expanded)) {
        return ExpandCollapseState_Expanded;
    }
    return ExpandCollapseState_Collapsed;
}

CONTROLTYPEID control_type(SemanticRole role) noexcept {
    switch (role) {
    case SemanticRole::generic: return UIA_GroupControlTypeId;
    case SemanticRole::group: return UIA_GroupControlTypeId;
    case SemanticRole::static_text: return UIA_TextControlTypeId;
    case SemanticRole::button: return UIA_ButtonControlTypeId;
    case SemanticRole::check_box: return UIA_CheckBoxControlTypeId;
    case SemanticRole::radio_button: return UIA_RadioButtonControlTypeId;
    case SemanticRole::link: return UIA_HyperlinkControlTypeId;
    case SemanticRole::text_box: return UIA_EditControlTypeId;
    case SemanticRole::list: return UIA_ListControlTypeId;
    case SemanticRole::list_item: return UIA_ListItemControlTypeId;
    // A checked list's item is a list item with the toggle pattern.
    case SemanticRole::check_list_item: return UIA_ListItemControlTypeId;
    case SemanticRole::combo_box: return UIA_ComboBoxControlTypeId;
    case SemanticRole::slider: return UIA_SliderControlTypeId;
    case SemanticRole::scroll_bar: return UIA_ScrollBarControlTypeId;
    case SemanticRole::progress_bar: return UIA_ProgressBarControlTypeId;
    // UIA has no chart control type: a figure is an image that names
    // itself (UIA_LocalizedControlTypePropertyId).
    case SemanticRole::image:
    case SemanticRole::figure: return UIA_ImageControlTypeId;
    case SemanticRole::document: return UIA_DocumentControlTypeId;
    // UIA has no heading control type: text that names itself "heading".
    case SemanticRole::heading: return UIA_TextControlTypeId;
    case SemanticRole::tab_group: return UIA_TabControlTypeId;
    case SemanticRole::tab: return UIA_TabItemControlTypeId;
    case SemanticRole::split_pane: return UIA_PaneControlTypeId;
    case SemanticRole::numeric_field: return UIA_SpinnerControlTypeId;
    case SemanticRole::tool_tip: return UIA_ToolTipControlTypeId;
    // A date field with a drop-down calendar, as MSAA's drop list is.
    case SemanticRole::date_picker: return UIA_ComboBoxControlTypeId;
    case SemanticRole::calendar: return UIA_CalendarControlTypeId;
    case SemanticRole::date_cell: return UIA_DataItemControlTypeId;
    case SemanticRole::property_grid: return UIA_TableControlTypeId;
    case SemanticRole::property_group: return UIA_GroupControlTypeId;
    case SemanticRole::property_row: return UIA_DataItemControlTypeId;
    case SemanticRole::menu_bar: return UIA_MenuBarControlTypeId;
    case SemanticRole::menu_bar_item: return UIA_MenuItemControlTypeId;
    case SemanticRole::menu: return UIA_MenuControlTypeId;
    case SemanticRole::menu_item: return UIA_MenuItemControlTypeId;
    case SemanticRole::separator: return UIA_SeparatorControlTypeId;
    case SemanticRole::toolbar: return UIA_ToolBarControlTypeId;
    case SemanticRole::radio_group: return UIA_GroupControlTypeId;
    case SemanticRole::split_button: return UIA_SplitButtonControlTypeId;
    // A button that opens a menu: a button with the expand-collapse pattern.
    case SemanticRole::menu_button: return UIA_ButtonControlTypeId;
    case SemanticRole::pane: return UIA_PaneControlTypeId;
    // The content a tab shows is a pane, as a tab item's content is.
    case SemanticRole::tab_panel: return UIA_PaneControlTypeId;
    // The stage A vocabulary (12.13). A tree grid is a data grid whose rows
    // are tree items; a cell is a data item, as a grid's cells are; a dialog
    // inside the window is a pane with IsDialog; a live region is a group
    // with a polite LiveSetting.
    case SemanticRole::tree: return UIA_TreeControlTypeId;
    case SemanticRole::tree_item: return UIA_TreeItemControlTypeId;
    case SemanticRole::table: return UIA_TableControlTypeId;
    case SemanticRole::row: return UIA_DataItemControlTypeId;
    case SemanticRole::cell: return UIA_DataItemControlTypeId;
    case SemanticRole::column_header: return UIA_HeaderItemControlTypeId;
    case SemanticRole::row_header: return UIA_HeaderItemControlTypeId;
    case SemanticRole::tree_grid: return UIA_DataGridControlTypeId;
    case SemanticRole::dialog: return UIA_PaneControlTypeId;
    case SemanticRole::status_bar: return UIA_StatusBarControlTypeId;
    case SemanticRole::live_region: return UIA_GroupControlTypeId;
    // UIA has no meter control type; a meter reads as a progress bar.
    case SemanticRole::meter: return UIA_ProgressBarControlTypeId;
    // A switch is a button with the Toggle pattern (checkable_role), as
    // WinUI's ToggleSwitch is; a search box is an edit that names itself.
    case SemanticRole::toggle_switch: return UIA_ButtonControlTypeId;
    case SemanticRole::search_box: return UIA_EditControlTypeId;
    case SemanticRole::count: return UIA_GroupControlTypeId;
    }
    return UIA_GroupControlTypeId;
}

// -- VARIANT and SAFEARRAY helpers -----------------------------------------

void set_bool(VARIANT* out, bool value) noexcept {
    (*out).vt = VT_BOOL;
    (*out).boolVal = value ? VARIANT_TRUE : VARIANT_FALSE;
}

void set_int(VARIANT* out, int value) noexcept {
    (*out).vt = VT_I4;
    (*out).lVal = value;
}

// Leaves `out` VT_EMPTY for empty text, so UI Automation supplies its
// default.
HRESULT set_text(VARIANT* out, std::string_view text) noexcept {
    BSTR value = nullptr;
    const HRESULT status = utf8_to_bstr(text, &value);
    if (FAILED(status)) {
        return status;
    }
    if (value == nullptr) {
        return S_OK;
    }
    (*out).vt = VT_BSTR;
    (*out).bstrVal = value;
    return S_OK;
}

HRESULT set_wide_text(VARIANT* out, const wchar_t* text) noexcept {
    BSTR value = SysAllocString(text);
    if (value == nullptr) {
        return E_OUTOFMEMORY;
    }
    (*out).vt = VT_BSTR;
    (*out).bstrVal = value;
    return S_OK;
}

// The four 32-bit runtime ID parts after UiaAppendRuntimeId: the scope's
// and the node's runtime IDs, high half first.
constexpr LONG runtime_id_length = 5;

int high_half(std::uint64_t value) noexcept {
    const std::uint32_t half = static_cast<std::uint32_t>(value >> 32U);
    return static_cast<int>(half);
}

int low_half(std::uint64_t value) noexcept {
    const std::uint32_t half = static_cast<std::uint32_t>(value & 0xFFFFFFFFULL);
    return static_cast<int>(half);
}

// Puts `element`'s provider at `index` of a VT_UNKNOWN array, which takes
// its own reference; `element`'s is released.
HRESULT put_element(SAFEARRAY* array, LONG index, IRawElementProviderSimple* element) noexcept {
    IUnknown* unknown = static_cast<IUnknown*>(element);
    const HRESULT status = SafeArrayPutElement(array, &index, unknown);
    (*element).Release();
    return status;
}

// -- the provider ----------------------------------------------------------

class UiaElement final : public IRawElementProviderSimple,
                         public IRawElementProviderFragment,
                         public IRawElementProviderFragmentRoot,
                         public IInvokeProvider,
                         public IToggleProvider,
                         public IValueProvider,
                         public IRangeValueProvider,
                         public IExpandCollapseProvider,
                         public ISelectionItemProvider,
                         public ISelectionProvider,
                         public IGridProvider,
                         public IGridItemProvider,
                         public ITableProvider,
                         public ITableItemProvider,
                         public IScrollItemProvider,
                         public IScrollProvider,
                         public ITextProvider2,
                         public gui_forms::LibraryAllocated {
public:
    UiaElement(std::shared_ptr<SemanticSource> source, SemanticElementId id) noexcept
        : source_(std::move(source)), id_(id) {}
    UiaElement(const UiaElement&) = delete;
    UiaElement& operator=(const UiaElement&) = delete;

    // IUnknown.
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    // IRawElementProviderSimple.
    HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* out) override;
    HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID pattern, IUnknown** out) override;
    HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID property, VARIANT* out) override;
    HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** out) override;

    // IRawElementProviderFragment.
    HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection direction,
                                       IRawElementProviderFragment** out) override;
    HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** out) override;
    HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* out) override;
    HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** out) override;
    HRESULT STDMETHODCALLTYPE SetFocus() override;
    HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** out) override;

    // IRawElementProviderFragmentRoot (answered by every element; UI
    // Automation asks the root).
    HRESULT STDMETHODCALLTYPE ElementProviderFromPoint(double x, double y,
                                                       IRawElementProviderFragment** out) override;
    HRESULT STDMETHODCALLTYPE GetFocus(IRawElementProviderFragment** out) override;

    // IInvokeProvider.
    HRESULT STDMETHODCALLTYPE Invoke() override;

    // IToggleProvider.
    HRESULT STDMETHODCALLTYPE Toggle() override;
    HRESULT STDMETHODCALLTYPE get_ToggleState(ToggleState* out) override;

    // IValueProvider and IRangeValueProvider; get_IsReadOnly serves both
    // (read-only when the node is or when it takes no value).
    HRESULT STDMETHODCALLTYPE SetValue(LPCWSTR value) override;
    HRESULT STDMETHODCALLTYPE get_Value(BSTR* out) override;
    HRESULT STDMETHODCALLTYPE get_IsReadOnly(BOOL* out) override;
    HRESULT STDMETHODCALLTYPE SetValue(double value) override;
    HRESULT STDMETHODCALLTYPE get_Value(double* out) override;
    HRESULT STDMETHODCALLTYPE get_Maximum(double* out) override;
    HRESULT STDMETHODCALLTYPE get_Minimum(double* out) override;
    HRESULT STDMETHODCALLTYPE get_LargeChange(double* out) override;
    HRESULT STDMETHODCALLTYPE get_SmallChange(double* out) override;

    // IExpandCollapseProvider.
    HRESULT STDMETHODCALLTYPE Expand() override;
    HRESULT STDMETHODCALLTYPE Collapse() override;
    HRESULT STDMETHODCALLTYPE get_ExpandCollapseState(ExpandCollapseState* out) override;

    // ISelectionItemProvider.
    HRESULT STDMETHODCALLTYPE Select() override;
    HRESULT STDMETHODCALLTYPE AddToSelection() override;
    HRESULT STDMETHODCALLTYPE RemoveFromSelection() override;
    HRESULT STDMETHODCALLTYPE get_IsSelected(BOOL* out) override;
    HRESULT STDMETHODCALLTYPE get_SelectionContainer(IRawElementProviderSimple** out) override;

    // ISelectionProvider and ITextProvider, which share GetSelection: a
    // text node's ranges (windows_text_automation.hpp), else the selected
    // items. No node offers both patterns, since a text box has no
    // selectable children.
    HRESULT STDMETHODCALLTYPE GetSelection(SAFEARRAY** out) override;
    HRESULT STDMETHODCALLTYPE get_CanSelectMultiple(BOOL* out) override;
    HRESULT STDMETHODCALLTYPE get_IsSelectionRequired(BOOL* out) override;

    // IGridProvider: rows and columns count from zero, as UI Automation
    // counts them; the tree's indices count from one.
    HRESULT STDMETHODCALLTYPE GetItem(int row, int column, IRawElementProviderSimple** out) override;
    HRESULT STDMETHODCALLTYPE get_RowCount(int* out) override;
    HRESULT STDMETHODCALLTYPE get_ColumnCount(int* out) override;

    // IGridItemProvider.
    HRESULT STDMETHODCALLTYPE get_Row(int* out) override;
    HRESULT STDMETHODCALLTYPE get_Column(int* out) override;
    HRESULT STDMETHODCALLTYPE get_RowSpan(int* out) override;
    HRESULT STDMETHODCALLTYPE get_ColumnSpan(int* out) override;
    HRESULT STDMETHODCALLTYPE get_ContainingGrid(IRawElementProviderSimple** out) override;

    // ITableProvider: the table's row and column headers, in tree order,
    // row-major.
    HRESULT STDMETHODCALLTYPE GetRowHeaders(SAFEARRAY** out) override;
    HRESULT STDMETHODCALLTYPE GetColumnHeaders(SAFEARRAY** out) override;
    HRESULT STDMETHODCALLTYPE get_RowOrColumnMajor(RowOrColumnMajor* out) override;

    // ITableItemProvider: the headers of a cell's row and column, matched
    // by index within its containing grid.
    HRESULT STDMETHODCALLTYPE GetRowHeaderItems(SAFEARRAY** out) override;
    HRESULT STDMETHODCALLTYPE GetColumnHeaderItems(SAFEARRAY** out) override;

    // IScrollItemProvider: scrolls the node's control into view
    // (SemanticSource::reveal).
    HRESULT STDMETHODCALLTYPE ScrollIntoView() override;

    // IScrollProvider: a node that scrolls (SemanticNode::scroll, gui-study
    // item 13), in percent of its reachable range; a scroll reaches the
    // control as the user's would (SemanticAction::scroll).
    HRESULT STDMETHODCALLTYPE Scroll(ScrollAmount horizontal, ScrollAmount vertical) override;
    HRESULT STDMETHODCALLTYPE SetScrollPercent(double horizontal, double vertical) override;
    HRESULT STDMETHODCALLTYPE get_HorizontalScrollPercent(double* out) override;
    HRESULT STDMETHODCALLTYPE get_VerticalScrollPercent(double* out) override;
    HRESULT STDMETHODCALLTYPE get_HorizontalViewSize(double* out) override;
    HRESULT STDMETHODCALLTYPE get_VerticalViewSize(double* out) override;
    HRESULT STDMETHODCALLTYPE get_HorizontallyScrollable(BOOL* out) override;
    HRESULT STDMETHODCALLTYPE get_VerticallyScrollable(BOOL* out) override;

    // ITextProvider and ITextProvider2 (windows_text_automation.hpp). Text
    // holds no embedded objects or annotations.
    HRESULT STDMETHODCALLTYPE GetVisibleRanges(SAFEARRAY** out) override;
    HRESULT STDMETHODCALLTYPE RangeFromChild(IRawElementProviderSimple* child,
                                             ITextRangeProvider** out) override;
    HRESULT STDMETHODCALLTYPE RangeFromPoint(UiaPoint point, ITextRangeProvider** out) override;
    HRESULT STDMETHODCALLTYPE get_DocumentRange(ITextRangeProvider** out) override;
    HRESULT STDMETHODCALLTYPE get_SupportedTextSelection(SupportedTextSelection* out) override;
    HRESULT STDMETHODCALLTYPE RangeFromAnnotation(IRawElementProviderSimple* annotation,
                                                  ITextRangeProvider** out) override;
    HRESULT STDMETHODCALLTYPE GetCaretRange(BOOL* active, ITextRangeProvider** out) override;

private:
    ~UiaElement() = default;

    // Takes a snapshot into `client` and finds this element's node.
    HRESULT resolve(SemanticTreeRef& client, SemanticLocation& self);
    // As resolve, and refuses a node that does not offer `pattern`.
    HRESULT resolve_pattern(PATTERNID pattern, SemanticTreeRef& client,
                            SemanticLocation& self);
    // Performs `action` on this element's node, which must offer `pattern`.
    HRESULT act(PATTERNID pattern, SemanticAction action, std::string_view value);
    // A new element for the located node, as IRawElementProviderFragment.
    HRESULT fragment_for(const SemanticLocation& location,
                         IRawElementProviderFragment** out) noexcept;
    HRESULT property_value(const SemanticNode& client, const SemanticLocation& self,
                           PROPERTYID property, VARIANT* out) noexcept;
    HRESULT controller_for(const SemanticNode& client, const SemanticNode& tab,
                           VARIANT* out) noexcept;
    // LabeledBy: the element of the node's label, found by stable ID.
    HRESULT labelled_by(const SemanticNode& client, const SemanticNode& node, VARIANT* out) noexcept;
    // The elements of the nodes `ids` name, as a VT_UNKNOWN array; ids that
    // name no node are left out, and none leaves `out` empty.
    HRESULT element_array(const SemanticNode& client, const std::vector<std::string>& ids, VARIANT* out) noexcept;
    // One axis fact of this element's scroll (IScrollProvider's getters).
    HRESULT scroll_fact(bool horizontal, bool view_size, double* out);
    // The headers of `role` (row_header or column_header) below the grid at
    // `grid`, all of them or only those whose index matches `index`, as a
    // VT_UNKNOWN array of elements.
    HRESULT header_array(const SemanticLocation& grid, SemanticRole role, stxlib::Optional<std::size_t> index,
                         SAFEARRAY** out) noexcept;
    // The table headers (ITableProvider) or a cell's headers
    // (ITableItemProvider) of `role`.
    HRESULT table_headers(SemanticRole role, SAFEARRAY** out);
    HRESULT item_headers(SemanticRole role, SAFEARRAY** out);
    // ISelectionProvider::GetSelection for the located node.
    HRESULT item_selection(const SemanticLocation& self, SAFEARRAY** out) noexcept;

    std::atomic<ULONG> references_{1U};
    std::shared_ptr<SemanticSource> source_;
    SemanticElementId id_;
private:
    // The COM methods' bodies: each method calls its own through the
    // fail-fast boundary (site "windows.UiaElement.<method>").
    HRESULT answer_QueryInterface(REFIID iid, void** out);
    ULONG answer_AddRef();
    ULONG answer_Release();
    HRESULT answer_get_ProviderOptions(ProviderOptions* out);
    HRESULT answer_GetPatternProvider(PATTERNID pattern, IUnknown** out);
    HRESULT answer_GetPropertyValue(PROPERTYID property, VARIANT* out);
    HRESULT answer_get_HostRawElementProvider(IRawElementProviderSimple** out);
    HRESULT answer_Navigate(NavigateDirection direction, IRawElementProviderFragment** out);
    HRESULT answer_GetRuntimeId(SAFEARRAY** out);
    HRESULT answer_get_BoundingRectangle(UiaRect* out);
    HRESULT answer_GetEmbeddedFragmentRoots(SAFEARRAY** out);
    HRESULT answer_SetFocus();
    HRESULT answer_get_FragmentRoot(IRawElementProviderFragmentRoot** out);
    HRESULT answer_ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** out);
    HRESULT answer_GetFocus(IRawElementProviderFragment** out);
    HRESULT answer_Invoke();
    HRESULT answer_Toggle();
    HRESULT answer_get_ToggleState(ToggleState* out);
    HRESULT answer_SetValue(LPCWSTR value);
    HRESULT answer_get_Value(BSTR* out);
    HRESULT answer_get_IsReadOnly(BOOL* out);
    // IRangeValueProvider's SetValue and get_Value, named apart from
    // IValueProvider's so that call_failing_fast names one member each.
    HRESULT answer_SetRangeValue(double value);
    HRESULT answer_get_RangeValue(double* out);
    HRESULT answer_get_Maximum(double* out);
    HRESULT answer_get_Minimum(double* out);
    HRESULT answer_get_LargeChange(double* out);
    HRESULT answer_get_SmallChange(double* out);
    HRESULT answer_Expand();
    HRESULT answer_Collapse();
    HRESULT answer_get_ExpandCollapseState(ExpandCollapseState* out);
    HRESULT answer_Select();
    HRESULT answer_AddToSelection();
    HRESULT answer_RemoveFromSelection();
    HRESULT answer_get_IsSelected(BOOL* out);
    HRESULT answer_get_SelectionContainer(IRawElementProviderSimple** out);
    HRESULT answer_GetSelection(SAFEARRAY** out);
    HRESULT answer_GetVisibleRanges(SAFEARRAY** out);
    HRESULT answer_RangeFromChild(IRawElementProviderSimple* child, ITextRangeProvider** out);
    HRESULT answer_RangeFromPoint(UiaPoint point, ITextRangeProvider** out);
    HRESULT answer_get_DocumentRange(ITextRangeProvider** out);
    HRESULT answer_get_SupportedTextSelection(SupportedTextSelection* out);
    HRESULT answer_RangeFromAnnotation(IRawElementProviderSimple* annotation, ITextRangeProvider** out);
    HRESULT answer_GetCaretRange(BOOL* active, ITextRangeProvider** out);
    HRESULT answer_get_CanSelectMultiple(BOOL* out);
    HRESULT answer_get_IsSelectionRequired(BOOL* out);
    HRESULT answer_GetItem(int row, int column, IRawElementProviderSimple** out);
    HRESULT answer_get_RowCount(int* out);
    HRESULT answer_get_ColumnCount(int* out);
    HRESULT answer_get_Row(int* out);
    HRESULT answer_get_Column(int* out);
    HRESULT answer_get_RowSpan(int* out);
    HRESULT answer_get_ColumnSpan(int* out);
    HRESULT answer_get_ContainingGrid(IRawElementProviderSimple** out);
    HRESULT answer_GetRowHeaders(SAFEARRAY** out);
    HRESULT answer_GetColumnHeaders(SAFEARRAY** out);
    HRESULT answer_get_RowOrColumnMajor(RowOrColumnMajor* out);
    HRESULT answer_GetRowHeaderItems(SAFEARRAY** out);
    HRESULT answer_GetColumnHeaderItems(SAFEARRAY** out);
    HRESULT answer_ScrollIntoView();
    HRESULT answer_Scroll(ScrollAmount horizontal, ScrollAmount vertical);
    HRESULT answer_SetScrollPercent(double horizontal, double vertical);
    HRESULT answer_get_HorizontalScrollPercent(double* out);
    HRESULT answer_get_VerticalScrollPercent(double* out);
    HRESULT answer_get_HorizontalViewSize(double* out);
    HRESULT answer_get_VerticalViewSize(double* out);
    HRESULT answer_get_HorizontallyScrollable(BOOL* out);
    HRESULT answer_get_VerticallyScrollable(BOOL* out);
};

// Performs a press posted by IInvokeProvider::Invoke on the window's next
// dispatcher turn: UI Automation requires Invoke to return without waiting
// for the action, which may open a modal dialog. It finds the element
// again first, so an element whose control went in between does nothing.
struct PostedInvoke final {
    std::shared_ptr<SemanticSource> source;
    SemanticElementId id;

    void operator()() const;
};

void PostedInvoke::operator()() const {
    SemanticTreeRef client;
    if (!(*source).snapshot(client)) {
        return;
    }
    SemanticLocation location;
    if (!locate_semantic_element(*client, id, location)) {
        return;
    }
    if (!(*source).perform(location, SemanticAction::press, {})) {
        return;
    }
    if (!UiaClientsAreListening()) {
        return;
    }
    IRawElementProviderSimple* element = make_automation_element(source, id);
    if (element == nullptr) {
        return;
    }
    UiaRaiseAutomationEvent(element, UIA_Invoke_InvokedEventId);
    (*element).Release();
}

HRESULT UiaElement::resolve(SemanticTreeRef& client, SemanticLocation& self) {
    if (!(*source_).snapshot(client)) {
        return element_not_available;
    }
    if (!locate_semantic_element(*client, id_, self)) {
        return element_not_available;
    }
    return S_OK;
}

HRESULT UiaElement::resolve_pattern(PATTERNID pattern, SemanticTreeRef& client,
                                    SemanticLocation& self) {
    const HRESULT status = resolve(client, self);
    if (FAILED(status)) {
        return status;
    }
    if (self.parent == nullptr || !supports_pattern(*self.node, pattern)) {
        return invalid_operation;
    }
    return S_OK;
}

HRESULT UiaElement::act(PATTERNID pattern, SemanticAction action,
                        std::string_view value) {
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(pattern, client, self);
    if (FAILED(status)) {
        return status;
    }
    if (!has_semantic_state((*self.node).states, SemanticState::enabled)) {
        return element_not_enabled;
    }
    if (!(*source_).perform(self, action, value)) {
        return invalid_operation;
    }
    return S_OK;
}

HRESULT UiaElement::fragment_for(const SemanticLocation& location,
                                 IRawElementProviderFragment** out) noexcept {
    UiaElement* element = new (std::nothrow) UiaElement(source_, location.id);
    if (element == nullptr) {
        return E_OUTOFMEMORY;
    }
    *out = static_cast<IRawElementProviderFragment*>(element);
    return S_OK;
}

HRESULT UiaElement::answer_QueryInterface(REFIID iid, void** out) {
    if (out == nullptr) {
        return E_POINTER;
    }
    *out = nullptr;
    if (iid == IID_IUnknown || iid == IID_IRawElementProviderSimple) {
        *out = static_cast<IRawElementProviderSimple*>(this);
    } else if (iid == IID_IRawElementProviderFragment) {
        *out = static_cast<IRawElementProviderFragment*>(this);
    } else if (iid == IID_IRawElementProviderFragmentRoot) {
        *out = static_cast<IRawElementProviderFragmentRoot*>(this);
    } else if (iid == IID_IInvokeProvider) {
        *out = static_cast<IInvokeProvider*>(this);
    } else if (iid == IID_IToggleProvider) {
        *out = static_cast<IToggleProvider*>(this);
    } else if (iid == IID_IValueProvider) {
        *out = static_cast<IValueProvider*>(this);
    } else if (iid == IID_IRangeValueProvider) {
        *out = static_cast<IRangeValueProvider*>(this);
    } else if (iid == IID_IExpandCollapseProvider) {
        *out = static_cast<IExpandCollapseProvider*>(this);
    } else if (iid == IID_ISelectionItemProvider) {
        *out = static_cast<ISelectionItemProvider*>(this);
    } else if (iid == IID_ISelectionProvider) {
        *out = static_cast<ISelectionProvider*>(this);
    } else if (iid == IID_IGridProvider) {
        *out = static_cast<IGridProvider*>(this);
    } else if (iid == IID_IGridItemProvider) {
        *out = static_cast<IGridItemProvider*>(this);
    } else if (iid == IID_ITableProvider) {
        *out = static_cast<ITableProvider*>(this);
    } else if (iid == IID_ITableItemProvider) {
        *out = static_cast<ITableItemProvider*>(this);
    } else if (iid == IID_IScrollItemProvider) {
        *out = static_cast<IScrollItemProvider*>(this);
    } else if (iid == IID_IScrollProvider) {
        *out = static_cast<IScrollProvider*>(this);
    } else if (iid == IID_ITextProvider) {
        *out = static_cast<ITextProvider*>(this);
    } else if (iid == IID_ITextProvider2) {
        *out = static_cast<ITextProvider2*>(this);
    } else {
        return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::QueryInterface(REFIID iid, void** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.QueryInterface", &UiaElement::answer_QueryInterface, *this, iid, out);
}

ULONG UiaElement::answer_AddRef() {
    const ULONG count = ++references_;
    return count;
}
ULONG STDMETHODCALLTYPE UiaElement::AddRef() {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.AddRef", &UiaElement::answer_AddRef, *this);
}

ULONG UiaElement::answer_Release() {
    const ULONG count = --references_;
    if (count == 0U) {
        delete this;
    }
    return count;
}
ULONG STDMETHODCALLTYPE UiaElement::Release() {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.Release", &UiaElement::answer_Release, *this);
}

HRESULT UiaElement::answer_get_ProviderOptions(ProviderOptions* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    // See windows_automation.hpp: COM threading keeps every call on the UI
    // thread.
    const int options = ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading;
    *out = static_cast<ProviderOptions>(options);
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_ProviderOptions(ProviderOptions* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_ProviderOptions", &UiaElement::answer_get_ProviderOptions, *this, out);
}

HRESULT UiaElement::answer_GetPatternProvider(PATTERNID pattern, IUnknown** out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = nullptr;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve(client, self);
    if (FAILED(status)) {
        return status;
    }
    if (self.parent == nullptr || !supports_pattern(*self.node, pattern)) {
        return S_OK;
    }
    *out = static_cast<IUnknown*>(static_cast<IRawElementProviderSimple*>(this));
    AddRef();
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::GetPatternProvider(PATTERNID pattern, IUnknown** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.GetPatternProvider", &UiaElement::answer_GetPatternProvider, *this, pattern, out);
}

// A tab's panel, then the general controlled nodes (gui-study item 7).
HRESULT UiaElement::controller_for(const SemanticNode& client, const SemanticNode& tab,
                                   VARIANT* out) noexcept {
    try {
        std::vector<std::string> ids{};
        if (!tab.controlled_panel.empty()) {
            ids.push_back(tab.controlled_panel);
        }
        for (const std::string& id : tab.controlled_nodes) {
            if (std::find(ids.begin(), ids.end(), id) == ids.end()) {
                ids.push_back(id);
            }
        }
        return element_array(client, ids, out);
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    }
}

HRESULT UiaElement::element_array(const SemanticNode& client, const std::vector<std::string>& ids,
                                  VARIANT* out) noexcept {
    const SemanticLocation client_at = client_location(client);
    std::vector<SemanticElementId> found{};
    try {
        found.reserve(ids.size());
        for (const std::string& id : ids) {
            SemanticLocation target;
            if (find_identity_location(client_at, id, target)) {
                found.push_back(target.id);
            }
        }
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    }
    if (found.empty()) {
        return S_OK;
    }
    SAFEARRAY* array = SafeArrayCreateVector(VT_UNKNOWN, 0, static_cast<ULONG>(found.size()));
    if (array == nullptr) {
        return E_OUTOFMEMORY;
    }
    for (std::size_t index = 0U; index < found.size(); ++index) {
        IRawElementProviderSimple* element = make_automation_element(source_, found[index]);
        if (element == nullptr) {
            SafeArrayDestroy(array);
            return E_OUTOFMEMORY;
        }
        const HRESULT status = put_element(array, static_cast<LONG>(index), element);
        if (FAILED(status)) {
            SafeArrayDestroy(array);
            return status;
        }
    }
    (*out).vt = VT_UNKNOWN | VT_ARRAY;
    (*out).parray = array;
    return S_OK;
}

HRESULT UiaElement::labelled_by(const SemanticNode& client, const SemanticNode& node, VARIANT* out) noexcept {
    SemanticLocation label;
    const SemanticLocation client_at = client_location(client);
    // Any node may label another (gui-study item 6), a virtual one too.
    if (!find_identity_location(client_at, node.labelled_by, label)) {
        return S_OK;
    }
    IRawElementProviderSimple* element = make_automation_element(source_, label.id);
    if (element == nullptr) {
        return E_OUTOFMEMORY;
    }
    (*out).vt = VT_UNKNOWN;
    (*out).punkVal = static_cast<IUnknown*>(element);
    return S_OK;
}

HRESULT UiaElement::property_value(const SemanticNode& client, const SemanticLocation& self,
                                   PROPERTYID property, VARIANT* out) noexcept {
    const SemanticNode& node = *self.node;
    const SemanticState states = node.states;
    // The fragment root is the window's client area. Apart from its name
    // and framework, the window's host provider supplies its properties
    // (control type Window, enabled, focusable, and so on).
    const bool root = self.parent == nullptr;
    if (root && property != UIA_NamePropertyId && property != UIA_FrameworkIdPropertyId) {
        return S_OK;
    }
    switch (property) {
    case UIA_ControlTypePropertyId:
        set_int(out, control_type(node.role));
        return S_OK;
    case UIA_LocalizedControlTypePropertyId:
        // Empty leaves UI Automation the control type's own name.
        if (node.role == SemanticRole::search_box) {
            return set_text(out, "search box");
        }
        if (node.role == SemanticRole::figure) {
            return set_text(out, "figure");
        }
        if (node.role == SemanticRole::heading) {
            return set_text(out, "heading");
        }
        return S_OK;
    case UIA_NamePropertyId: return set_text(out, node.name);
    case UIA_AutomationIdPropertyId: return set_text(out, node.stable_id);
    // The validation message of an invalid field, else the description (M9).
    case UIA_HelpTextPropertyId: return set_text(out, semantic_help_text(node));
    // The description with item status, item type and a length (gui-study
    // items 5 and 8), which screen readers read as the extended text.
    case UIA_FullDescriptionPropertyId: {
        try {
            return set_text(out, semantic_extended_description(node));
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        }
    }
    case UIA_FrameworkIdPropertyId: return set_wide_text(out, framework_id);
    case UIA_IsEnabledPropertyId:
        set_bool(out, has_semantic_state(states, SemanticState::enabled));
        return S_OK;
    case UIA_IsKeyboardFocusablePropertyId:
        set_bool(out, has_semantic_state(states, SemanticState::focusable));
        return S_OK;
    case UIA_HasKeyboardFocusPropertyId:
        set_bool(out, has_semantic_state(states, SemanticState::focused));
        return S_OK;
    // Off screen while hidden or scrolled out of what its ancestors show.
    case UIA_IsOffscreenPropertyId:
        set_bool(out, !has_semantic_state(states, SemanticState::visible) || node.clipped);
        return S_OK;
    case UIA_LabeledByPropertyId:
        if (node.labelled_by.empty()) {
            return S_OK;
        }
        return labelled_by(client, node, out);
#if defined(UIA_HeadingLevelPropertyId) && defined(HeadingLevel_None)
    // A heading's level, one to nine (HeadingLevel1 to HeadingLevel9);
    // deeper levels read as nine. Narrator and NVDA navigate by it.
    case UIA_HeadingLevelPropertyId: {
        if (node.role != SemanticRole::heading) {
            return S_OK;
        }
        const std::size_t level = node.level.present() ? std::clamp<std::size_t>(*node.level.value(), 1U, 9U) : 0U;
        set_int(out, HeadingLevel_None + static_cast<int>(level));
        return S_OK;
    }
#endif
    case UIA_IsPasswordPropertyId:
        set_bool(out, has_semantic_state(states, SemanticState::protected_content));
        return S_OK;
    case UIA_IsDataValidForFormPropertyId:
        set_bool(out, !has_semantic_state(states, SemanticState::invalid));
        return S_OK;
    case UIA_IsControlElementPropertyId:
    case UIA_IsContentElementPropertyId:
        set_bool(out, true);
        return S_OK;
    case UIA_PositionInSetPropertyId:
        // A position is published with its set size or not at all.
        if (node.position_in_set.absent() || node.set_size.absent()) {
            return S_OK;
        }
        set_int(out, static_cast<int>(*node.position_in_set.value()));
        return S_OK;
    case UIA_SizeOfSetPropertyId:
        if (node.position_in_set.absent() || node.set_size.absent()) {
            return S_OK;
        }
        set_int(out, static_cast<int>(*node.set_size.value()));
        return S_OK;
    case UIA_OrientationPropertyId:
        if (node.orientation.absent()) {
            return S_OK;
        }
        if (*node.orientation.value() == SemanticOrientation::vertical) {
            set_int(out, OrientationType_Vertical);
        } else {
            set_int(out, OrientationType_Horizontal);
        }
        return S_OK;
    case UIA_ControllerForPropertyId:
        if (node.controlled_panel.empty() && node.controlled_nodes.empty()) {
            return S_OK;
        }
        return controller_for(client, node, out);
    // The nodes describing this one, the error message first (gui-study
    // items 5 and 6).
    case UIA_DescribedByPropertyId:
        if (node.described_by.empty()) {
            return S_OK;
        }
        return element_array(client, node.described_by, out);
    // The chords that run the node's command (item 3), comma-joined.
    case UIA_AcceleratorKeyPropertyId: {
        if (node.shortcuts.empty()) {
            return S_OK;
        }
        try {
            std::string keys{};
            for (const std::string& chord : node.shortcuts) {
                if (!keys.empty()) {
                    keys += ", ";
                }
                keys += chord;
            }
            return set_text(out, keys);
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        }
    }
    // The node's language as an LCID (item 4); a tag Windows does not know
    // publishes nothing and the window's culture applies.
    case UIA_CulturePropertyId: {
        if (node.language.empty()) {
            return S_OK;
        }
        // A tag is ASCII letters, digits and '-' (Control::set_semantic_language)
        // and at most 63 bytes: widened in place, no allocation.
        std::array<wchar_t, 64U> tag{};
        if (node.language.size() >= tag.size()) {
            return S_OK;
        }
        for (std::size_t index = 0U; index < node.language.size(); ++index) {
            tag[index] = static_cast<wchar_t>(static_cast<unsigned char>(node.language[index]));
        }
        const LCID culture = LocaleNameToLCID(tag.data(), 0);
        if (culture == 0U) {
            return S_OK;
        }
        set_int(out, static_cast<int>(culture));
        return S_OK;
    }
    case UIA_IsRequiredForFormPropertyId:
        set_bool(out, has_semantic_state(states, SemanticState::required));
        return S_OK;
    case UIA_ItemStatusPropertyId:
        if (node.item_status.empty()) {
            return S_OK;
        }
        return set_text(out, node.item_status);
    case UIA_ItemTypePropertyId:
        if (node.item_type.empty()) {
            return S_OK;
        }
        return set_text(out, node.item_type);
#if defined(UIA_LandmarkTypePropertyId)
    // Landmarks (item 8): a region is a custom landmark named "region".
    case UIA_LandmarkTypePropertyId:
        switch (node.landmark) {
        case SemanticLandmark::main: set_int(out, UIA_MainLandmarkTypeId); return S_OK;
        case SemanticLandmark::navigation: set_int(out, UIA_NavigationLandmarkTypeId); return S_OK;
        case SemanticLandmark::search: set_int(out, UIA_SearchLandmarkTypeId); return S_OK;
        case SemanticLandmark::form: set_int(out, UIA_FormLandmarkTypeId); return S_OK;
        case SemanticLandmark::region: set_int(out, UIA_CustomLandmarkTypeId); return S_OK;
        case SemanticLandmark::none: break;
        }
        return S_OK;
    case UIA_LocalizedLandmarkTypePropertyId:
        if (node.landmark != SemanticLandmark::region) {
            return S_OK;
        }
        return set_text(out, "region");
#endif
#if defined(UIA_IsPeripheralPropertyId)
    // Beside the work (item 9): a toast, a callout.
    case UIA_IsPeripheralPropertyId:
        set_bool(out, node.peripheral);
        return S_OK;
#endif
    case UIA_AccessKeyPropertyId: {
        // A mnemonic is reached with Alt, as Win32 publishes it.
        if (node.access_key.empty()) {
            return S_OK;
        }
        const std::string key = "Alt+" + node.access_key;
        return set_text(out, key);
    }
    case UIA_LevelPropertyId:
        if (node.level.absent()) {
            return S_OK;
        }
        set_int(out, static_cast<int>(*node.level.value()));
        return S_OK;
    case UIA_IsDialogPropertyId:
        set_bool(out, node.role == SemanticRole::dialog);
        return S_OK;
    case UIA_LiveSettingPropertyId:
        if (node.role != SemanticRole::live_region) {
            return S_OK;
        }
        set_int(out, node.assertive ? Assertive : Polite);
        return S_OK;
    default: return S_OK;
    }
}

HRESULT UiaElement::answer_GetPropertyValue(PROPERTYID property, VARIANT* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    VariantInit(out);
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve(client, self);
    if (FAILED(status)) {
        return status;
    }
    return property_value(*client, self, property, out);
}
HRESULT STDMETHODCALLTYPE UiaElement::GetPropertyValue(PROPERTYID property, VARIANT* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.GetPropertyValue", &UiaElement::answer_GetPropertyValue, *this, property, out);
}

HRESULT UiaElement::answer_get_HostRawElementProvider(IRawElementProviderSimple** out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = nullptr;
    // Only the fragment root is hosted by the window; fragments are not.
    if (id_ != SemanticElementId{}) {
        return S_OK;
    }
    if ((*source_).hwnd == nullptr) {
        return element_not_available;
    }
    return UiaHostProviderFromHwnd((*source_).hwnd, out);
}
HRESULT STDMETHODCALLTYPE UiaElement::get_HostRawElementProvider(IRawElementProviderSimple** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_HostRawElementProvider", &UiaElement::answer_get_HostRawElementProvider, *this, out);
}

HRESULT UiaElement::answer_Navigate(NavigateDirection direction,
                                               IRawElementProviderFragment** out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = nullptr;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve(client, self);
    if (FAILED(status)) {
        return status;
    }
    const std::size_t count = (*self.node).children.size();
    if (direction == NavigateDirection_FirstChild || direction == NavigateDirection_LastChild) {
        if (count == 0U) {
            return S_OK;
        }
        std::size_t index = 0U;
        if (direction == NavigateDirection_LastChild) {
            index = count - 1U;
        }
        return fragment_for(child_location(self, index), out);
    }
    // The fragment root's parent and siblings are the window's, which UI
    // Automation reaches through the host provider.
    SemanticLocation parent;
    if (!parent_semantic_location(*client, self, parent)) {
        return S_OK;
    }
    if (direction == NavigateDirection_Parent) {
        return fragment_for(parent, out);
    }
    const std::size_t siblings = (*parent.node).children.size();
    if (direction == NavigateDirection_NextSibling && self.index + 1U < siblings) {
        return fragment_for(child_location(parent, self.index + 1U), out);
    }
    if (direction == NavigateDirection_PreviousSibling && self.index > 0U) {
        return fragment_for(child_location(parent, self.index - 1U), out);
    }
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::Navigate(NavigateDirection direction, IRawElementProviderFragment** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.Navigate", &UiaElement::answer_Navigate, *this, direction, out);
}

HRESULT UiaElement::answer_GetRuntimeId(SAFEARRAY** out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = nullptr;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve(client, self);
    if (FAILED(status)) {
        return status;
    }
    // The fragment root takes the window's runtime ID.
    if (self.parent == nullptr) {
        return S_OK;
    }
    SAFEARRAY* array = SafeArrayCreateVector(VT_I4, 0, static_cast<ULONG>(runtime_id_length));
    if (array == nullptr) {
        return E_OUTOFMEMORY;
    }
    const int parts[runtime_id_length] = {
        UiaAppendRuntimeId, high_half(id_.scope), low_half(id_.scope), high_half(id_.node),
        low_half(id_.node)};
    for (LONG index = 0; index < runtime_id_length; ++index) {
        int part = parts[index];
        const HRESULT put = SafeArrayPutElement(array, &index, &part);
        if (FAILED(put)) {
            SafeArrayDestroy(array);
            return put;
        }
    }
    *out = array;
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::GetRuntimeId(SAFEARRAY** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.GetRuntimeId", &UiaElement::answer_GetRuntimeId, *this, out);
}

HRESULT UiaElement::answer_get_BoundingRectangle(UiaRect* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = UiaRect{0.0, 0.0, 0.0, 0.0};
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve(client, self);
    if (FAILED(status)) {
        return status;
    }
    const Rect bounds = (*self.node).bounds;
    const double scale = (*source_).scale;
    // A fragment root hosted in a window answers an empty rectangle, and UI
    // Automation takes the window's, while it covers the whole client
    // area. With a declared outer band it covers the content rectangle
    // only (the band hits nothing), and answers that.
    if (self.parent == nullptr) {
        RECT client_area{};
        GetClientRect((*source_).hwnd, &client_area);
        const bool whole_client = bounds.x <= 0.0 && bounds.y <= 0.0 &&
                                  std::round(bounds.width * scale) >= static_cast<double>(client_area.right) &&
                                  std::round(bounds.height * scale) >= static_cast<double>(client_area.bottom);
        if (whole_client) {
            return S_OK;
        }
    }
    // A node with no area answers the empty rectangle, as UI Automation
    // reports one to its clients.
    const double width = std::round(bounds.width * scale);
    const double height = std::round(bounds.height * scale);
    if (width <= 0.0 || height <= 0.0) {
        return S_OK;
    }
    POINT origin{};
    ClientToScreen((*source_).hwnd, &origin);
    (*out).left = origin.x + std::round(bounds.x * scale);
    (*out).top = origin.y + std::round(bounds.y * scale);
    (*out).width = width;
    (*out).height = height;
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_BoundingRectangle(UiaRect* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_BoundingRectangle", &UiaElement::answer_get_BoundingRectangle, *this, out);
}

HRESULT UiaElement::answer_GetEmbeddedFragmentRoots(SAFEARRAY** out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = nullptr;
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::GetEmbeddedFragmentRoots(SAFEARRAY** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.GetEmbeddedFragmentRoots", &UiaElement::answer_GetEmbeddedFragmentRoots, *this, out);
}

HRESULT UiaElement::answer_SetFocus() {
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve(client, self);
    if (FAILED(status)) {
        return status;
    }
    if (self.parent == nullptr) {
        ::SetFocus((*source_).hwnd);
        return S_OK;
    }
    if (!has_semantic_state((*self.node).states, SemanticState::focusable)) {
        return invalid_operation;
    }
    if (!(*source_).perform(self, SemanticAction::focus, {})) {
        return invalid_operation;
    }
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::SetFocus() {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.SetFocus", &UiaElement::answer_SetFocus, *this);
}

HRESULT UiaElement::answer_get_FragmentRoot(IRawElementProviderFragmentRoot** out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = nullptr;
    if ((*source_).model.get() == nullptr) {
        return element_not_available;
    }
    UiaElement* root = new (std::nothrow) UiaElement(source_, SemanticElementId{});
    if (root == nullptr) {
        return E_OUTOFMEMORY;
    }
    *out = static_cast<IRawElementProviderFragmentRoot*>(root);
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_FragmentRoot(IRawElementProviderFragmentRoot** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_FragmentRoot", &UiaElement::answer_get_FragmentRoot, *this, out);
}

HRESULT UiaElement::answer_ElementProviderFromPoint(double x, double y,
                                                               IRawElementProviderFragment** out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = nullptr;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve(client, self);
    if (FAILED(status)) {
        return status;
    }
    POINT origin{};
    ClientToScreen((*source_).hwnd, &origin);
    const double scale = (*source_).scale;
    const double logical_x = (x - origin.x) / scale;
    const double logical_y = (y - origin.y) / scale;
    SemanticLocation hit;
    if (!hit_semantic_location(self, logical_x, logical_y, hit)) {
        return S_OK;
    }
    return fragment_for(hit, out);
}
HRESULT STDMETHODCALLTYPE UiaElement::ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.ElementProviderFromPoint", &UiaElement::answer_ElementProviderFromPoint, *this, x, y, out);
}

HRESULT UiaElement::answer_GetFocus(IRawElementProviderFragment** out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = nullptr;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve(client, self);
    if (FAILED(status)) {
        return status;
    }
    SemanticLocation focused;
    if (!find_state_location(self, SemanticState::focused, focused)) {
        return S_OK;
    }
    if (focused.id == id_) {
        return S_OK;
    }
    return fragment_for(focused, out);
}
HRESULT STDMETHODCALLTYPE UiaElement::GetFocus(IRawElementProviderFragment** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.GetFocus", &UiaElement::answer_GetFocus, *this, out);
}

HRESULT UiaElement::answer_Invoke() {
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_InvokePatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    if (!has_semantic_state((*self.node).states, SemanticState::enabled)) {
        return element_not_enabled;
    }
    Window* const model = (*source_).model.get();
    if (model == nullptr) {
        return element_not_available;
    }
    const DispatchOperation posted =
        (*model).begin_invoke(std::function<void()>(PostedInvoke{source_, id_}));
    if (posted.state() == DispatchOperationState::invalid) {
        return invalid_operation;
    }
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::Invoke() {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.Invoke", &UiaElement::answer_Invoke, *this);
}

HRESULT UiaElement::answer_Toggle() {
    return act(UIA_TogglePatternId, SemanticAction::press, {});
}
HRESULT STDMETHODCALLTYPE UiaElement::Toggle() {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.Toggle", &UiaElement::answer_Toggle, *this);
}

HRESULT UiaElement::answer_get_ToggleState(ToggleState* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = ToggleState_Off;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_TogglePatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    *out = toggle_state(*self.node);
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_ToggleState(ToggleState* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_ToggleState", &UiaElement::answer_get_ToggleState, *this, out);
}

HRESULT UiaElement::answer_SetValue(LPCWSTR value) {
    if (value == nullptr) {
        return E_INVALIDARG;
    }
    std::string text;
    const std::wstring_view wide(value);
    if (wide.size() > maximum_value_length) {
        return E_INVALIDARG;
    }
    if (!utf8_from_wide(wide, text)) {
        return E_INVALIDARG;
    }
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_ValuePatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    if (read_only_value(*self.node)) {
        return invalid_operation;
    }
    return act(UIA_ValuePatternId, SemanticAction::set_value, text);
}
HRESULT STDMETHODCALLTYPE UiaElement::SetValue(LPCWSTR value) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.SetValue", &UiaElement::answer_SetValue, *this, value);
}

HRESULT UiaElement::answer_get_Value(BSTR* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = nullptr;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_ValuePatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    const HRESULT converted = utf8_to_bstr((*self.node).value, out);
    if (FAILED(converted)) {
        return converted;
    }
    // An empty value is an empty string, not a missing one.
    if (*out == nullptr) {
        *out = SysAllocString(L"");
    }
    if (*out == nullptr) {
        return E_OUTOFMEMORY;
    }
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_Value(BSTR* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_Value", &UiaElement::answer_get_Value, *this, out);
}

HRESULT UiaElement::answer_get_IsReadOnly(BOOL* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = TRUE;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve(client, self);
    if (FAILED(status)) {
        return status;
    }
    const bool offered = supports_pattern(*self.node, UIA_ValuePatternId) ||
                         supports_pattern(*self.node, UIA_RangeValuePatternId);
    if (self.parent == nullptr || !offered) {
        return invalid_operation;
    }
    *out = read_only_value(*self.node) ? TRUE : FALSE;
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_IsReadOnly(BOOL* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_IsReadOnly", &UiaElement::answer_get_IsReadOnly, *this, out);
}

HRESULT UiaElement::answer_SetRangeValue(double value) {
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_RangeValuePatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    const SemanticNode& node = *self.node;
    if (read_only_value(node)) {
        return invalid_operation;
    }
    if (!std::isfinite(value)) {
        return E_INVALIDARG;
    }
    if (node.minimum_value.present() && value < *node.minimum_value.value()) {
        return E_INVALIDARG;
    }
    if (node.maximum_value.present() && value > *node.maximum_value.value()) {
        return E_INVALIDARG;
    }
    // The shortest decimal text that reads back as `value`.
    char text[64]{};
    const std::to_chars_result written = std::to_chars(text, text + sizeof(text), value);
    if (written.ec != std::errc()) {
        return E_INVALIDARG;
    }
    const std::string_view number(text, static_cast<std::size_t>(written.ptr - text));
    return act(UIA_RangeValuePatternId, SemanticAction::set_value, number);
}
HRESULT STDMETHODCALLTYPE UiaElement::SetValue(double value) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.SetValue", &UiaElement::answer_SetRangeValue, *this, value);
}

HRESULT UiaElement::answer_get_RangeValue(double* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = 0.0;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_RangeValuePatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    *out = *(*self.node).numeric_value.value();
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_Value(double* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_Value", &UiaElement::answer_get_RangeValue, *this, out);
}

HRESULT UiaElement::answer_get_Maximum(double* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = 0.0;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_RangeValuePatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    const SemanticNode& node = *self.node;
    *out = node.maximum_value.present() ? *node.maximum_value.value() : *node.numeric_value.value();
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_Maximum(double* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_Maximum", &UiaElement::answer_get_Maximum, *this, out);
}

HRESULT UiaElement::answer_get_Minimum(double* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = 0.0;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_RangeValuePatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    const SemanticNode& node = *self.node;
    *out = node.minimum_value.present() ? *node.minimum_value.value() : *node.numeric_value.value();
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_Minimum(double* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_Minimum", &UiaElement::answer_get_Minimum, *this, out);
}

// A node's large_step and small_step; zero, for a node that publishes none,
// tells a client no step is known.
HRESULT UiaElement::answer_get_LargeChange(double* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = 0.0;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_RangeValuePatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    if ((*self.node).large_step.present()) {
        *out = *(*self.node).large_step.value();
    }
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_LargeChange(double* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_LargeChange", &UiaElement::answer_get_LargeChange, *this, out);
}

HRESULT UiaElement::answer_get_SmallChange(double* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = 0.0;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_RangeValuePatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    if ((*self.node).small_step.present()) {
        *out = *(*self.node).small_step.value();
    }
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_SmallChange(double* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_SmallChange", &UiaElement::answer_get_SmallChange, *this, out);
}

HRESULT UiaElement::answer_Expand() {
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_ExpandCollapsePatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    SemanticAction action = SemanticAction::show_menu;
    if (semantic_has_action(*self.node, SemanticAction::expand)) {
        action = SemanticAction::expand;
    }
    if (has_semantic_state((*self.node).states, SemanticState::expanded)) {
        return S_OK;
    }
    return act(UIA_ExpandCollapsePatternId, action, {});
}
HRESULT STDMETHODCALLTYPE UiaElement::Expand() {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.Expand", &UiaElement::answer_Expand, *this);
}

HRESULT UiaElement::answer_Collapse() {
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_ExpandCollapsePatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    if (!has_semantic_state((*self.node).states, SemanticState::expanded)) {
        return S_OK;
    }
    return act(UIA_ExpandCollapsePatternId, SemanticAction::collapse, {});
}
HRESULT STDMETHODCALLTYPE UiaElement::Collapse() {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.Collapse", &UiaElement::answer_Collapse, *this);
}

HRESULT UiaElement::answer_get_ExpandCollapseState(ExpandCollapseState* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = ExpandCollapseState_Collapsed;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_ExpandCollapsePatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    *out = expand_collapse_state(*self.node);
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_ExpandCollapseState(ExpandCollapseState* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_ExpandCollapseState", &UiaElement::answer_get_ExpandCollapseState, *this, out);
}

HRESULT UiaElement::answer_Select() {
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_SelectionItemPatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    // A radio button is selected by pressing it.
    SemanticAction action = SemanticAction::select;
    if ((*self.node).role == SemanticRole::radio_button) {
        action = SemanticAction::press;
    }
    return act(UIA_SelectionItemPatternId, action, {});
}
HRESULT STDMETHODCALLTYPE UiaElement::Select() {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.Select", &UiaElement::answer_Select, *this);
}

HRESULT UiaElement::answer_AddToSelection() {
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_SelectionItemPatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    // The tree has single selection only: adding is allowed only for the
    // item already selected.
    if (selected_item(*self.node)) {
        return S_OK;
    }
    return invalid_operation;
}
HRESULT STDMETHODCALLTYPE UiaElement::AddToSelection() {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.AddToSelection", &UiaElement::answer_AddToSelection, *this);
}

HRESULT UiaElement::answer_RemoveFromSelection() {
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_SelectionItemPatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    if (!selected_item(*self.node)) {
        return S_OK;
    }
    return invalid_operation;
}
HRESULT STDMETHODCALLTYPE UiaElement::RemoveFromSelection() {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.RemoveFromSelection", &UiaElement::answer_RemoveFromSelection, *this);
}

HRESULT UiaElement::answer_get_IsSelected(BOOL* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = FALSE;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_SelectionItemPatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    *out = selected_item(*self.node) ? TRUE : FALSE;
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_IsSelected(BOOL* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_IsSelected", &UiaElement::answer_get_IsSelected, *this, out);
}

HRESULT UiaElement::answer_get_SelectionContainer(IRawElementProviderSimple** out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = nullptr;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_SelectionItemPatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    SemanticLocation parent;
    if (!parent_semantic_location(*client, self, parent)) {
        return S_OK;
    }
    if (!selection_pattern(*parent.node)) {
        return S_OK;
    }
    *out = make_automation_element(source_, parent.id);
    if (*out == nullptr) {
        return E_OUTOFMEMORY;
    }
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_SelectionContainer(IRawElementProviderSimple** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_SelectionContainer", &UiaElement::answer_get_SelectionContainer, *this, out);
}

HRESULT UiaElement::answer_GetSelection(SAFEARRAY** out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = nullptr;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve(client, self);
    if (FAILED(status)) {
        return status;
    }
    if (self.parent != nullptr && text_pattern(*self.node)) {
        return text_selection_ranges(source_, id_, out);
    }
    if (self.parent == nullptr || !selection_pattern(*self.node)) {
        return invalid_operation;
    }
    return item_selection(self, out);
}
HRESULT STDMETHODCALLTYPE UiaElement::GetSelection(SAFEARRAY** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.GetSelection", &UiaElement::answer_GetSelection, *this, out);
}

HRESULT UiaElement::item_selection(const SemanticLocation& self, SAFEARRAY** out) noexcept {
    const std::vector<SemanticNode>& children = (*self.node).children;
    ULONG count = 0U;
    for (const SemanticNode& child : children) {
        if (selection_item_pattern(child) && selected_item(child)) {
            ++count;
        }
    }
    SAFEARRAY* array = SafeArrayCreateVector(VT_UNKNOWN, 0, count);
    if (array == nullptr) {
        return E_OUTOFMEMORY;
    }
    LONG position = 0;
    for (std::size_t index = 0; index < children.size(); ++index) {
        const SemanticNode& child = children[index];
        if (!selection_item_pattern(child) || !selected_item(child)) {
            continue;
        }
        const SemanticLocation child_at = child_location(self, index);
        IRawElementProviderSimple* element = make_automation_element(source_, child_at.id);
        if (element == nullptr) {
            SafeArrayDestroy(array);
            return E_OUTOFMEMORY;
        }
        const HRESULT put = put_element(array, position, element);
        if (FAILED(put)) {
            SafeArrayDestroy(array);
            return put;
        }
        ++position;
    }
    *out = array;
    return S_OK;
}

HRESULT UiaElement::answer_GetVisibleRanges(SAFEARRAY** out) {
    return text_visible_ranges(source_, id_, out);
}
HRESULT STDMETHODCALLTYPE UiaElement::GetVisibleRanges(SAFEARRAY** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.GetVisibleRanges", &UiaElement::answer_GetVisibleRanges, *this, out);
}

HRESULT UiaElement::answer_RangeFromChild(IRawElementProviderSimple*,
                                                     ITextRangeProvider** out) {
    if (out != nullptr) {
        *out = nullptr;
    }
    return E_INVALIDARG;
}
HRESULT STDMETHODCALLTYPE UiaElement::RangeFromChild(IRawElementProviderSimple* unnamed_0, ITextRangeProvider** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.RangeFromChild", &UiaElement::answer_RangeFromChild, *this, unnamed_0, out);
}

HRESULT UiaElement::answer_RangeFromPoint(UiaPoint point, ITextRangeProvider** out) {
    return text_range_from_point(source_, id_, point, out);
}
HRESULT STDMETHODCALLTYPE UiaElement::RangeFromPoint(UiaPoint point, ITextRangeProvider** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.RangeFromPoint", &UiaElement::answer_RangeFromPoint, *this, point, out);
}

HRESULT UiaElement::answer_get_DocumentRange(ITextRangeProvider** out) {
    return text_document_range(source_, id_, out);
}
HRESULT STDMETHODCALLTYPE UiaElement::get_DocumentRange(ITextRangeProvider** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_DocumentRange", &UiaElement::answer_get_DocumentRange, *this, out);
}

HRESULT UiaElement::answer_get_SupportedTextSelection(SupportedTextSelection* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = SupportedTextSelection_None;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_TextPatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    *out = SupportedTextSelection_Single;
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_SupportedTextSelection(SupportedTextSelection* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_SupportedTextSelection", &UiaElement::answer_get_SupportedTextSelection, *this, out);
}

HRESULT UiaElement::answer_RangeFromAnnotation(IRawElementProviderSimple*,
                                                          ITextRangeProvider** out) {
    if (out != nullptr) {
        *out = nullptr;
    }
    return E_INVALIDARG;
}
HRESULT STDMETHODCALLTYPE UiaElement::RangeFromAnnotation(IRawElementProviderSimple* unnamed_0, ITextRangeProvider** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.RangeFromAnnotation", &UiaElement::answer_RangeFromAnnotation, *this, unnamed_0, out);
}

HRESULT UiaElement::answer_GetCaretRange(BOOL* active, ITextRangeProvider** out) {
    return text_caret_range(source_, id_, active, out);
}
HRESULT STDMETHODCALLTYPE UiaElement::GetCaretRange(BOOL* active, ITextRangeProvider** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.GetCaretRange", &UiaElement::answer_GetCaretRange, *this, active, out);
}

HRESULT UiaElement::answer_get_CanSelectMultiple(BOOL* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = FALSE;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_SelectionPatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    if (has_semantic_state((*self.node).states, SemanticState::multiselectable)) {
        *out = TRUE;
    }
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_CanSelectMultiple(BOOL* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_CanSelectMultiple", &UiaElement::answer_get_CanSelectMultiple, *this, out);
}

HRESULT UiaElement::answer_get_IsSelectionRequired(BOOL* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = FALSE;
    SemanticTreeRef client;
    SemanticLocation self;
    return resolve_pattern(UIA_SelectionPatternId, client, self);
}
HRESULT STDMETHODCALLTYPE UiaElement::get_IsSelectionRequired(BOOL* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_IsSelectionRequired", &UiaElement::answer_get_IsSelectionRequired, *this, out);
}

// The first node at or below `at`, in tree order, that is the grid item at
// `row_index` and `column_index` (counting from one). Returns false, leaving
// `found` unchanged, when there is none: the cell is outside the grid or not
// realized (only the visible rows and columns publish cells).
//
// The search skips the subtree of any node that carries another row's
// index, since a row publishes only its own cells, and does not descend
// into a cell, so one call visits the rows and the wanted row's cells
// rather than every cell of the grid (audit P4).
// Recurses once per semantic level: at most the control nesting limit
// (64) plus maximum_virtual_semantic_depth (16) levels, both enforced
// before a snapshot is published (semantic_types.hpp).
bool find_grid_item(const SemanticLocation& at, std::size_t row_index, std::size_t column_index,
                    SemanticLocation& found) noexcept {
    const SemanticNode& node = *at.node;
    if (grid_item_pattern(node)) {
        if (*node.row_index.value() != row_index || *node.column_index.value() != column_index) {
            return false;
        }
        found = at;
        return true;
    }
    if (node.row_index.present() && *node.row_index.value() != row_index) {
        return false;
    }
    const std::size_t count = node.children.size();
    for (std::size_t index = 0; index < count; ++index) {
        if (find_grid_item(child_location(at, index), row_index, column_index, found)) {
            return true;
        }
    }
    return false;
}

HRESULT UiaElement::answer_GetItem(int row, int column, IRawElementProviderSimple** out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = nullptr;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_GridPatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    if (row < 0 || column < 0) {
        return E_INVALIDARG;
    }
    const std::size_t row_index = static_cast<std::size_t>(row) + 1U;
    const std::size_t column_index = static_cast<std::size_t>(column) + 1U;
    if (row_index > *(*self.node).row_count.value() || column_index > *(*self.node).column_count.value()) {
        return E_INVALIDARG;
    }
    SemanticLocation item;
    // A cell in range that is not realized has no element: none is returned.
    if (!find_grid_item(self, row_index, column_index, item)) {
        return S_OK;
    }
    *out = make_automation_element(source_, item.id);
    if (*out == nullptr) {
        return E_OUTOFMEMORY;
    }
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::GetItem(int row, int column, IRawElementProviderSimple** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.GetItem", &UiaElement::answer_GetItem, *this, row, column, out);
}

HRESULT UiaElement::answer_get_RowCount(int* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = 0;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_GridPatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    const std::size_t count = std::min<std::size_t>(*(*self.node).row_count.value(), INT_MAX);
    *out = static_cast<int>(count);
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_RowCount(int* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_RowCount", &UiaElement::answer_get_RowCount, *this, out);
}

HRESULT UiaElement::answer_get_ColumnCount(int* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = 0;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_GridPatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    const std::size_t count = std::min<std::size_t>(*(*self.node).column_count.value(), INT_MAX);
    *out = static_cast<int>(count);
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_ColumnCount(int* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_ColumnCount", &UiaElement::answer_get_ColumnCount, *this, out);
}

HRESULT UiaElement::answer_get_Row(int* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = 0;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_GridItemPatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    const std::size_t row = std::min<std::size_t>(*(*self.node).row_index.value() - 1U, INT_MAX);
    *out = static_cast<int>(row);
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_Row(int* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_Row", &UiaElement::answer_get_Row, *this, out);
}

HRESULT UiaElement::answer_get_Column(int* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = 0;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_GridItemPatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    const std::size_t column = std::min<std::size_t>(*(*self.node).column_index.value() - 1U, INT_MAX);
    *out = static_cast<int>(column);
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_Column(int* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_Column", &UiaElement::answer_get_Column, *this, out);
}

// The tree has no spanning cells: every cell spans one row and one column.
HRESULT UiaElement::answer_get_RowSpan(int* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = 1;
    SemanticTreeRef client;
    SemanticLocation self;
    return resolve_pattern(UIA_GridItemPatternId, client, self);
}
HRESULT STDMETHODCALLTYPE UiaElement::get_RowSpan(int* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_RowSpan", &UiaElement::answer_get_RowSpan, *this, out);
}

HRESULT UiaElement::answer_get_ColumnSpan(int* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = 1;
    SemanticTreeRef client;
    SemanticLocation self;
    return resolve_pattern(UIA_GridItemPatternId, client, self);
}
HRESULT STDMETHODCALLTYPE UiaElement::get_ColumnSpan(int* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_ColumnSpan", &UiaElement::answer_get_ColumnSpan, *this, out);
}

// The nearest ancestor that is a grid, or none.
HRESULT UiaElement::answer_get_ContainingGrid(IRawElementProviderSimple** out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = nullptr;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_GridItemPatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    SemanticLocation at = self;
    SemanticLocation parent;
    while (parent_semantic_location(*client, at, parent)) {
        if (grid_pattern(*parent.node)) {
            *out = make_automation_element(source_, parent.id);
            if (*out == nullptr) {
                return E_OUTOFMEMORY;
            }
            return S_OK;
        }
        at = parent;
    }
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_ContainingGrid(IRawElementProviderSimple** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_ContainingGrid", &UiaElement::answer_get_ContainingGrid, *this, out);
}

// -- tables and scrolling --------------------------------------------------

// Appends to `found` every node of `role` at or below `at` whose index (the
// column index for column headers, the row index for row headers) is
// `index`, or every one when `index` is absent. Does not descend into a
// cell: headers are never inside cells.
// Recurses once per semantic level: at most the control nesting limit
// (64) plus maximum_virtual_semantic_depth (16) levels, both enforced
// before a snapshot is published (semantic_types.hpp).
void collect_headers(const SemanticLocation& at, SemanticRole role, stxlib::Optional<std::size_t> index,
                     std::vector<SemanticElementId>& found) {
    const SemanticNode& node = *at.node;
    if (node.role == role) {
        const stxlib::Optional<std::size_t>& own =
            role == SemanticRole::column_header ? node.column_index : node.row_index;
        if (index.absent() || own == index) {
            found.push_back(at.id);
        }
        return;
    }
    if (node.role == SemanticRole::cell) {
        return;
    }
    const std::size_t count = node.children.size();
    for (std::size_t child = 0; child < count; ++child) {
        collect_headers(child_location(at, child), role, index, found);
    }
}

HRESULT UiaElement::header_array(const SemanticLocation& grid, SemanticRole role,
                                 stxlib::Optional<std::size_t> index, SAFEARRAY** out) noexcept {
    std::vector<SemanticElementId> found;
    try {
        collect_headers(grid, role, index, found);
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    }
    SAFEARRAY* array = SafeArrayCreateVector(VT_UNKNOWN, 0, static_cast<ULONG>(found.size()));
    if (array == nullptr) {
        return E_OUTOFMEMORY;
    }
    for (std::size_t position = 0; position < found.size(); ++position) {
        IRawElementProviderSimple* element = make_automation_element(source_, found[position]);
        if (element == nullptr) {
            SafeArrayDestroy(array);
            return E_OUTOFMEMORY;
        }
        const HRESULT put = put_element(array, static_cast<LONG>(position), element);
        if (FAILED(put)) {
            SafeArrayDestroy(array);
            return put;
        }
    }
    *out = array;
    return S_OK;
}

HRESULT UiaElement::table_headers(SemanticRole role, SAFEARRAY** out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = nullptr;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_TablePatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    return header_array(self, role, stxlib::Optional<std::size_t>::none(), out);
}

HRESULT UiaElement::item_headers(SemanticRole role, SAFEARRAY** out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    *out = nullptr;
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_TableItemPatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    // The headers live in the containing grid, matched by the cell's index.
    SemanticLocation at = self;
    SemanticLocation parent;
    while (parent_semantic_location(*client, at, parent)) {
        if (grid_pattern(*parent.node)) {
            const stxlib::Optional<std::size_t> index =
                role == SemanticRole::column_header ? (*self.node).column_index : (*self.node).row_index;
            return header_array(parent, role, index, out);
        }
        at = parent;
    }
    *out = SafeArrayCreateVector(VT_UNKNOWN, 0, 0U);
    if (*out == nullptr) {
        return E_OUTOFMEMORY;
    }
    return S_OK;
}

HRESULT UiaElement::answer_GetRowHeaders(SAFEARRAY** out) {
    return table_headers(SemanticRole::row_header, out);
}
HRESULT STDMETHODCALLTYPE UiaElement::GetRowHeaders(SAFEARRAY** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.GetRowHeaders", &UiaElement::answer_GetRowHeaders, *this, out);
}

HRESULT UiaElement::answer_GetColumnHeaders(SAFEARRAY** out) {
    return table_headers(SemanticRole::column_header, out);
}
HRESULT STDMETHODCALLTYPE UiaElement::GetColumnHeaders(SAFEARRAY** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.GetColumnHeaders", &UiaElement::answer_GetColumnHeaders, *this, out);
}

HRESULT UiaElement::answer_get_RowOrColumnMajor(RowOrColumnMajor* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    // Rows hold their cells.
    *out = RowOrColumnMajor_RowMajor;
    SemanticTreeRef client;
    SemanticLocation self;
    return resolve_pattern(UIA_TablePatternId, client, self);
}
HRESULT STDMETHODCALLTYPE UiaElement::get_RowOrColumnMajor(RowOrColumnMajor* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_RowOrColumnMajor", &UiaElement::answer_get_RowOrColumnMajor, *this, out);
}

HRESULT UiaElement::answer_GetRowHeaderItems(SAFEARRAY** out) {
    return item_headers(SemanticRole::row_header, out);
}
HRESULT STDMETHODCALLTYPE UiaElement::GetRowHeaderItems(SAFEARRAY** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.GetRowHeaderItems", &UiaElement::answer_GetRowHeaderItems, *this, out);
}

HRESULT UiaElement::answer_GetColumnHeaderItems(SAFEARRAY** out) {
    return item_headers(SemanticRole::column_header, out);
}
HRESULT STDMETHODCALLTYPE UiaElement::GetColumnHeaderItems(SAFEARRAY** out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.GetColumnHeaderItems", &UiaElement::answer_GetColumnHeaderItems, *this, out);
}

HRESULT UiaElement::answer_ScrollIntoView() {
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_ScrollItemPatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    if (!(*source_).reveal(self)) {
        return invalid_operation;
    }
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::ScrollIntoView() {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.ScrollIntoView", &UiaElement::answer_ScrollIntoView, *this);
}

namespace {

// UI Automation's scroll amount as the snapshot's.
SemanticScrollAmount semantic_amount_of(ScrollAmount amount) noexcept {
    switch (amount) {
    case ScrollAmount_LargeDecrement: return SemanticScrollAmount::large_decrement;
    case ScrollAmount_SmallDecrement: return SemanticScrollAmount::small_decrement;
    case ScrollAmount_LargeIncrement: return SemanticScrollAmount::large_increment;
    case ScrollAmount_SmallIncrement: return SemanticScrollAmount::small_increment;
    case ScrollAmount_NoAmount: break;
    }
    return SemanticScrollAmount::none;
}

// A percent UI Automation passes, as the request's: UIA_ScrollPatternNoScroll
// leaves the axis; anything else must lie in [0, 100].
bool scroll_percent_of(double percent, stxlib::Optional<double>& published) noexcept {
    if (percent == UIA_ScrollPatternNoScroll) {
        return true;
    }
    if (!std::isfinite(percent) || percent < 0.0 || percent > 100.0) {
        return false;
    }
    published = stxlib::Optional<double>::of(percent);
    return true;
}

} // namespace

HRESULT UiaElement::answer_Scroll(ScrollAmount horizontal, ScrollAmount vertical) {
    try {
        SemanticScrollRequest request{};
        request.horizontal = semantic_amount_of(horizontal);
        request.vertical = semantic_amount_of(vertical);
        const std::string text = semantic_scroll_request_text(request);
        return act(UIA_ScrollPatternId, SemanticAction::scroll, text);
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    }
}
HRESULT STDMETHODCALLTYPE UiaElement::Scroll(ScrollAmount horizontal, ScrollAmount vertical) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.Scroll", &UiaElement::answer_Scroll, *this,
                                                horizontal, vertical);
}

HRESULT UiaElement::answer_SetScrollPercent(double horizontal, double vertical) {
    try {
        SemanticScrollRequest request{};
        if (!scroll_percent_of(horizontal, request.horizontal_percent) ||
            !scroll_percent_of(vertical, request.vertical_percent)) {
            return E_INVALIDARG;
        }
        const std::string text = semantic_scroll_request_text(request);
        return act(UIA_ScrollPatternId, SemanticAction::scroll, text);
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    }
}
HRESULT STDMETHODCALLTYPE UiaElement::SetScrollPercent(double horizontal, double vertical) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.SetScrollPercent",
                                                &UiaElement::answer_SetScrollPercent, *this, horizontal, vertical);
}

HRESULT UiaElement::scroll_fact(bool horizontal, bool view_size, double* out) {
    if (out == nullptr) {
        return E_INVALIDARG;
    }
    SemanticTreeRef client;
    SemanticLocation self;
    const HRESULT status = resolve_pattern(UIA_ScrollPatternId, client, self);
    if (FAILED(status)) {
        return status;
    }
    const SemanticScroll* const scroll = (*self.node).scroll.value();
    const SemanticScrollAxis& axis = horizontal ? (*scroll).horizontal : (*scroll).vertical;
    if (!axis.scrolls) {
        *out = view_size ? 100.0 : UIA_ScrollPatternNoScroll;
        return S_OK;
    }
    *out = view_size ? axis.view_size : axis.position;
    return S_OK;
}

HRESULT UiaElement::answer_get_HorizontalScrollPercent(double* out) { return scroll_fact(true, false, out); }
HRESULT STDMETHODCALLTYPE UiaElement::get_HorizontalScrollPercent(double* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_HorizontalScrollPercent",
                                                &UiaElement::answer_get_HorizontalScrollPercent, *this, out);
}
HRESULT UiaElement::answer_get_VerticalScrollPercent(double* out) { return scroll_fact(false, false, out); }
HRESULT STDMETHODCALLTYPE UiaElement::get_VerticalScrollPercent(double* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_VerticalScrollPercent",
                                                &UiaElement::answer_get_VerticalScrollPercent, *this, out);
}
HRESULT UiaElement::answer_get_HorizontalViewSize(double* out) { return scroll_fact(true, true, out); }
HRESULT STDMETHODCALLTYPE UiaElement::get_HorizontalViewSize(double* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_HorizontalViewSize",
                                                &UiaElement::answer_get_HorizontalViewSize, *this, out);
}
HRESULT UiaElement::answer_get_VerticalViewSize(double* out) { return scroll_fact(false, true, out); }
HRESULT STDMETHODCALLTYPE UiaElement::get_VerticalViewSize(double* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_VerticalViewSize",
                                                &UiaElement::answer_get_VerticalViewSize, *this, out);
}

HRESULT UiaElement::answer_get_HorizontallyScrollable(BOOL* out) {
    double percent = 0.0;
    const HRESULT status = scroll_fact(true, false, &percent);
    if (out == nullptr || FAILED(status)) {
        return out == nullptr ? E_INVALIDARG : status;
    }
    *out = percent == UIA_ScrollPatternNoScroll ? FALSE : TRUE;
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_HorizontallyScrollable(BOOL* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_HorizontallyScrollable",
                                                &UiaElement::answer_get_HorizontallyScrollable, *this, out);
}
HRESULT UiaElement::answer_get_VerticallyScrollable(BOOL* out) {
    double percent = 0.0;
    const HRESULT status = scroll_fact(false, false, &percent);
    if (out == nullptr || FAILED(status)) {
        return out == nullptr ? E_INVALIDARG : status;
    }
    *out = percent == UIA_ScrollPatternNoScroll ? FALSE : TRUE;
    return S_OK;
}
HRESULT STDMETHODCALLTYPE UiaElement::get_VerticallyScrollable(BOOL* out) {
    return gui_forms::detail::call_failing_fast("windows.UiaElement.get_VerticallyScrollable",
                                                &UiaElement::answer_get_VerticallyScrollable, *this, out);
}

// -- events ----------------------------------------------------------------

// One node of a published tree, by identity, for comparing two trees.
// A published node, its parent's identity (the client node has none) and
// whether it has one.
struct PublishedNode final {
    SemanticElementId id;
    const SemanticNode* node;
    SemanticElementId parent{};
    bool has_parent{};
};

struct PublishedNodeBefore final {
    bool operator()(const PublishedNode& left, const PublishedNode& right) const noexcept {
        if (left.id.scope != right.id.scope) {
            return left.id.scope < right.id.scope;
        }
        return left.id.node < right.id.node;
    }
};

// Recurses once per semantic level: at most the control nesting limit
// (64) plus maximum_virtual_semantic_depth (16) levels, both enforced
// before a snapshot is published (semantic_types.hpp).
void collect_published(const SemanticLocation& at, SemanticElementId parent, bool has_parent,
                       std::vector<PublishedNode>& nodes) {
    nodes.push_back(PublishedNode{at.id, at.node, parent, has_parent});
    const std::size_t count = (*at.node).children.size();
    for (std::size_t index = 0; index < count; ++index) {
        collect_published(child_location(at, index), at.id, true, nodes);
    }
}

// The entry for `id` in `sorted` (ordered by PublishedNodeBefore), or null.
const PublishedNode* find_published(const std::vector<PublishedNode>& sorted, SemanticElementId id) noexcept {
    const PublishedNode probe{id, nullptr, SemanticElementId{}, false};
    const std::vector<PublishedNode>::const_iterator found =
        std::lower_bound(sorted.begin(), sorted.end(), probe, PublishedNodeBefore{});
    if (found == sorted.end() || (*found).id != id) {
        return nullptr;
    }
    const PublishedNode* const entry = &*found;
    return entry;
}
const PublishedNode* find_published(std::vector<PublishedNode>&& sorted, SemanticElementId id) noexcept = delete;

// The parent of `id`, read from the current tree first, else the previous.
bool published_parent(const std::vector<PublishedNode>& after, const std::vector<PublishedNode>& before,
                      SemanticElementId id, SemanticElementId& parent) noexcept {
    const PublishedNode* entry = find_published(after, id);
    if (entry == nullptr) {
        entry = find_published(before, id);
    }
    if (entry == nullptr || !(*entry).has_parent) {
        return false;
    }
    parent = (*entry).parent;
    return true;
}

// Whether the identity set changed and, when it did, the nearest node of
// the current tree above every node that came or went (audit N97). Both
// lists are sorted by PublishedNodeBefore.
bool children_changed_at(const std::vector<PublishedNode>& before, const std::vector<PublishedNode>& after,
                         SemanticElementId& changed) {
    std::vector<SemanticElementId> parents;
    std::size_t old_index = 0U;
    std::size_t new_index = 0U;
    while (old_index < before.size() || new_index < after.size()) {
        const bool old_left = old_index < before.size();
        const bool new_left = new_index < after.size();
        if (old_left && new_left && before[old_index].id == after[new_index].id) {
            ++old_index;
            ++new_index;
            continue;
        }
        const bool removed = old_left && (!new_left || PublishedNodeBefore{}(before[old_index], after[new_index]));
        const PublishedNode& entry = removed ? before[old_index] : after[new_index];
        parents.push_back(entry.has_parent ? entry.parent : SemanticElementId{});
        if (removed) {
            ++old_index;
        } else {
            ++new_index;
        }
    }
    if (parents.empty()) {
        return false;
    }
    // The first changed parent's chain to the client, cut back to the part
    // every other changed parent reaches.
    std::vector<SemanticElementId> chain{parents.front()};
    SemanticElementId step = parents.front();
    SemanticElementId above{};
    while (published_parent(after, before, step, above)) {
        chain.push_back(above);
        step = above;
    }
    std::size_t common = 0U;
    for (std::size_t index = 1U; index < parents.size(); ++index) {
        SemanticElementId climbing = parents[index];
        bool reached = false;
        while (!reached) {
            const std::vector<SemanticElementId>::const_iterator met =
                std::find(chain.begin() + static_cast<std::ptrdiff_t>(common), chain.end(), climbing);
            if (met != chain.end()) {
                common = static_cast<std::size_t>(std::distance(chain.cbegin(), met));
                reached = true;
            } else if (!published_parent(after, before, climbing, climbing)) {
                common = chain.size() - 1U;
                reached = true;
            }
        }
    }
    // A common node that left the tree gives way to its nearest kept one.
    std::size_t kept = common;
    while (kept + 1U < chain.size() && chain[kept] != SemanticElementId{} &&
           find_published(after, chain[kept]) == nullptr) {
        ++kept;
    }
    changed = find_published(after, chain[kept]) != nullptr ? chain[kept] : SemanticElementId{};
    return true;
}

// Raises one property-changed event for `id` when `before` and `after`
// differ. `before` and `after` are VARIANTs the call clears.
// Raises the live-region event on the node `id`, whose name a reader then
// speaks at the polite LiveSetting the node publishes.
// An assertive live region (an error toast) also raises the Notification
// event (Windows 10 1709 and later), which readers speak at once, ahead of
// what they were saying; `node` is the region as published now.
void raise_live_region_changed(const std::shared_ptr<SemanticSource>& source, SemanticElementId id,
                               const SemanticNode& node) noexcept {
    IRawElementProviderSimple* element = make_automation_element(source, id);
    if (element == nullptr) {
        return;
    }
    UiaRaiseAutomationEvent(element, UIA_LiveRegionChangedEventId);
#if defined(NTDDI_WIN10_RS3) && NTDDI_VERSION >= NTDDI_WIN10_RS3
    if (node.assertive) {
        BSTR spoken = nullptr;
        BSTR activity = SysAllocString(L"GUI.Forms.LiveRegion");
        if (SUCCEEDED(utf8_to_bstr(node.name, &spoken)) && spoken != nullptr && activity != nullptr) {
            UiaRaiseNotificationEvent(element, NotificationKind_Other, NotificationProcessing_ImportantMostRecent,
                                      spoken, activity);
        }
        SysFreeString(spoken);
        SysFreeString(activity);
    }
#else
    static_cast<void>(node);
#endif
    (*element).Release();
}

// A menu appeared or went: MenuOpened on the new menu, MenuClosed on the one
// that went (readers announce a menu by these, not by focus alone).
void raise_menu_event(const std::shared_ptr<SemanticSource>& source, SemanticElementId id, EVENTID event) noexcept {
    IRawElementProviderSimple* element = make_automation_element(source, id);
    if (element == nullptr) {
        return;
    }
    UiaRaiseAutomationEvent(element, event);
    (*element).Release();
}

void raise_property_change(const std::shared_ptr<SemanticSource>& source, SemanticElementId id,
                           PROPERTYID property, VARIANT& before, VARIANT& after) noexcept {
    IRawElementProviderSimple* element = make_automation_element(source, id);
    if (element != nullptr) {
        UiaRaiseAutomationPropertyChangedEvent(element, property, before, after);
        (*element).Release();
    }
    VariantClear(&before);
    VariantClear(&after);
}

void raise_node_changes(const std::shared_ptr<SemanticSource>& source, SemanticElementId id,
                        const SemanticNode& before, const SemanticNode& after) noexcept {
    VARIANT old_value;
    VARIANT new_value;
    VariantInit(&old_value);
    VariantInit(&new_value);
    if (toggle_pattern(after) && toggle_state(before) != toggle_state(after)) {
        set_int(&old_value, toggle_state(before));
        set_int(&new_value, toggle_state(after));
        raise_property_change(source, id, UIA_ToggleToggleStatePropertyId, old_value, new_value);
    }
    if (expand_collapse_pattern(after) &&
        expand_collapse_state(before) != expand_collapse_state(after)) {
        set_int(&old_value, expand_collapse_state(before));
        set_int(&new_value, expand_collapse_state(after));
        raise_property_change(source, id, UIA_ExpandCollapseExpandCollapseStatePropertyId,
                              old_value, new_value);
    }
    if (selection_item_pattern(after) && selected_item(before) != selected_item(after)) {
        set_bool(&old_value, selected_item(before));
        set_bool(&new_value, selected_item(after));
        raise_property_change(source, id, UIA_SelectionItemIsSelectedPropertyId, old_value,
                              new_value);
        IRawElementProviderSimple* element = make_automation_element(source, id);
        if (element != nullptr && selected_item(after)) {
            UiaRaiseAutomationEvent(element, UIA_SelectionItem_ElementSelectedEventId);
        }
        if (element != nullptr) {
            (*element).Release();
        }
    }
    if (value_pattern(after) && before.value != after.value) {
        const HRESULT old_text = set_text(&old_value, before.value);
        const HRESULT new_text = set_text(&new_value, after.value);
        if (SUCCEEDED(old_text) && SUCCEEDED(new_text)) {
            raise_property_change(source, id, UIA_ValueValuePropertyId, old_value, new_value);
        } else {
            VariantClear(&old_value);
            VariantClear(&new_value);
        }
    }
    if (range_value_pattern(after) && before.numeric_value.present() && before.numeric_value != after.numeric_value) {
        old_value.vt = VT_R8;
        old_value.dblVal = *before.numeric_value.value();
        new_value.vt = VT_R8;
        new_value.dblVal = *after.numeric_value.value();
        raise_property_change(source, id, UIA_RangeValueValuePropertyId, old_value, new_value);
    }
    if (before.name != after.name) {
        const HRESULT old_text = set_text(&old_value, before.name);
        const HRESULT new_text = set_text(&new_value, after.name);
        if (SUCCEEDED(old_text) && SUCCEEDED(new_text)) {
            raise_property_change(source, id, UIA_NamePropertyId, old_value, new_value);
        } else {
            VariantClear(&old_value);
            VariantClear(&new_value);
        }
    }
    // A live region's name is its latest announcement (DK-51): a reader
    // speaks it on the live-region event.
    if (semantic_announcement_due(&before, after)) {
        raise_live_region_changed(source, id, after);
    }
    const bool enabled_before = has_semantic_state(before.states, SemanticState::enabled);
    const bool enabled_after = has_semantic_state(after.states, SemanticState::enabled);
    if (enabled_before != enabled_after) {
        set_bool(&old_value, enabled_before);
        set_bool(&new_value, enabled_after);
        raise_property_change(source, id, UIA_IsEnabledPropertyId, old_value, new_value);
    }
    raise_text_changes(source, id, before, after);
}

} // namespace

IRawElementProviderSimple* make_automation_element(const std::shared_ptr<SemanticSource>& source,
                                                   SemanticElementId id) noexcept {
    UiaElement* element = new (std::nothrow) UiaElement(source, id);
    if (element == nullptr) {
        return nullptr;
    }
    IRawElementProviderSimple* simple = static_cast<IRawElementProviderSimple*>(element);
    return simple;
}

void raise_automation_events(const std::shared_ptr<SemanticSource>& source,
                             const SemanticNode& previous, const SemanticNode& current) noexcept {
    std::vector<PublishedNode> before;
    std::vector<PublishedNode> after;
    collect_published(client_location(previous), SemanticElementId{}, false, before);
    collect_published(client_location(current), SemanticElementId{}, false, after);
    std::sort(before.begin(), before.end(), PublishedNodeBefore{});
    std::vector<PublishedNode> after_sorted = after;
    std::sort(after_sorted.begin(), after_sorted.end(), PublishedNodeBefore{});
    // Children changed only when nodes came or went: one event on the
    // nearest node above them says its subtree may have; clients read
    // that subtree again. A change of names, states or bounds alone
    // raises none (audit N97).
    SemanticElementId changed{};
    if (children_changed_at(before, after_sorted, changed)) {
        IRawElementProviderSimple* parent = make_automation_element(source, changed);
        if (parent != nullptr) {
            int no_runtime_id = 0;
            UiaRaiseStructureChangedEvent(parent, StructureChangeType_ChildrenInvalidated,
                                          &no_runtime_id, 0);
            (*parent).Release();
        }
    }
    // Menus that went are closed before anything that came is announced.
    for (const PublishedNode& entry : before) {
        if ((*entry.node).role != SemanticRole::menu || entry.id == SemanticElementId{}) {
            continue;
        }
        if (find_published(after_sorted, entry.id) == nullptr) {
            raise_menu_event(source, entry.id, UIA_MenuClosedEventId);
        }
    }
    SemanticElementId focus_before{};
    bool had_focus = false;
    for (const PublishedNode& entry : before) {
        if (has_semantic_state((*entry.node).states, SemanticState::focused)) {
            focus_before = entry.id;
            had_focus = true;
            break;
        }
    }
    for (const PublishedNode& entry : after) {
        const std::vector<PublishedNode>::const_iterator found = std::lower_bound(
            before.begin(), before.end(), entry, PublishedNodeBefore{});
        const bool both = found != before.end() && (*found).id == entry.id;
        if (both && entry.id != SemanticElementId{}) {
            raise_node_changes(source, entry.id, *(*found).node, *entry.node);
        }
        // A new node that announces on appearance (a toast) is spoken
        // as it appears.
        if (!both && entry.id != SemanticElementId{} && semantic_announcement_due(nullptr, *entry.node)) {
            raise_live_region_changed(source, entry.id, *entry.node);
        }
        if (!both && entry.id != SemanticElementId{} && (*entry.node).role == SemanticRole::menu) {
            raise_menu_event(source, entry.id, UIA_MenuOpenedEventId);
        }
        const bool focused = has_semantic_state((*entry.node).states, SemanticState::focused);
        if (focused && (!had_focus || focus_before != entry.id)) {
            IRawElementProviderSimple* element = make_automation_element(source, entry.id);
            if (element != nullptr) {
                UiaRaiseAutomationEvent(element, UIA_AutomationFocusChangedEventId);
                (*element).Release();
            }
        }
    }
}

} // namespace gui_forms::host
