#pragma once

// gui_forms::String: the membrane's text, a thin type over stxlib::Utf8String
// for the public records that hold text inside an optional (owner,
// 2026-11-27: "::string inside the membrane was overriden by our own type
// specification whose behavior would be appropriate and desirable").
//
// Why it exists. stxlib::Optional<Value> is copyable only when Value's copy
// cannot throw (optional.hpp), and std::string's copy can throw
// std::bad_alloc. A record holding stxlib::Optional<std::string> was
// therefore move-only, or needed a hand-written copy that could throw
// (PieSliceSelection had one). String's copy is noexcept: like
// stxlib::Utf8String and stxlib::Vector, an allocation the copy cannot have
// ends the process through stxlib::fail_fast (STXlib decision
// 2026-11-16-vocabulary-copy). So stxlib::Optional<String>, and a record of
// Strings, copies as plain data. When a caller wants the exhaustion
// reported instead, clone() returns it as a value; through the
// stxlib::FallibleCopy declaration below, stxlib::Optional<String>::clone()
// reports it too.
//
// Scope (owner's pilot, 2026-11-28): the records whose text sits in an
// optional, or that are themselves held in one: PieSliceSelection,
// TaskDialogResult, TreeListSelectionChange, ListViewLabelEdit, DockPanelId,
// PageId and DataGridView's CellKey. Everywhere else std::string stays.
//
// Text is well-formed UTF-8, always (Utf8String's invariant). Construction
// from standard text checks it: ill-formed bytes throw std::invalid_argument,
// as GUI.Forms' controls already do for invalid text, and change nothing.
// copy_of() reports the same refusal as a value instead.
//
// Caller code written for std::string compiles unchanged in most places:
// String converts implicitly from const char*, std::string_view and
// std::string; to std::string_view without copying (borrowed, see below);
// and to std::string by a copy (std::string's allocation, which throws
// std::bad_alloc as any std::string does). It compares with all four, and
// `+` with standard text gives a std::string. A function overloaded on both
// std::string and std::string_view cannot tell which conversion is meant:
// give it view() or to_std_string().
//
// Borrows: view(), data(), c_str() and the std::string_view conversion
// borrow from this string until it is assigned, moved from or destroyed. A
// temporary String refuses them (the rvalue forms are deleted), so a view
// of text that ends with the statement does not compile.

#include "gui_forms/export/application_export.hpp"

#include <cstddef>
#include <string>
#include <string_view>

#include <stxlib/fallible_copy.hpp>
#include <stxlib/result.hpp>
#include <stxlib/text.hpp>

namespace gui_forms {

class GUI_FORMS_API String final {
public:
    // The empty text; allocates nothing.
    String() noexcept = default;

    // A copy of standard text (a null pointer is the empty string). Implicit:
    // String stands for the standard text types at the membrane, and takes
    // each of them as they take one another. The conversion does work: it
    // validates the bytes, throws std::invalid_argument when they are not
    // well-formed UTF-8, and copies them; an allocation refused ends the
    // process through stxlib::fail_fast, as the copy does. copy_of reports
    // both as a value instead.
    String(const char* text);
    String(std::string_view text);
    String(const std::string& text);
    String(std::nullptr_t) = delete;

    // A copy of standard text, its refusal reported: invalid_argument for
    // ill-formed UTF-8 (the code is the offset of the first ill-formed byte,
    // as stxlib::validate_utf8 gives it), out_of_memory when the allocator
    // refuses. Nothing is held on failure.
    [[nodiscard]] static stxlib::OperationResult<String> copy_of(std::string_view text) noexcept;

    // The copy whose failure is reported: out_of_memory (or limit_exceeded)
    // instead of the ordinary copy's fail_fast. This string is unchanged.
    [[nodiscard]] stxlib::OperationResult<String> clone() const noexcept;

    // The ordinary copy (noexcept; exhaustion fails fast, see above). A move
    // leaves the source empty.
    String(const String& other) noexcept = default;
    String(String&& other) noexcept = default;
    String& operator=(const String& other) noexcept = default;
    String& operator=(String&& other) noexcept = default;
    ~String() = default;

    // ---- the bytes ------------------------------------------------------------

    [[nodiscard]] std::size_t size() const noexcept;
    [[nodiscard]] bool empty() const noexcept;

    // Borrowed from this string (see "Borrows").
    [[nodiscard]] std::string_view view() const& noexcept;
    std::string_view view() const&& = delete;
    operator std::string_view() const& noexcept;
    operator std::string_view() const&& = delete;
    // The bytes, followed by a NUL for a foreign call that wants a C string.
    [[nodiscard]] const char* data() const& noexcept;
    const char* data() const&& = delete;
    [[nodiscard]] const char* c_str() const& noexcept;
    const char* c_str() const&& = delete;

    // A standard copy of the text. Throws std::bad_alloc as std::string does.
    [[nodiscard]] std::string to_std_string() const;
    operator std::string() const;

    // The STXlib form, for code inside GUI.Forms that works in STXlib's
    // vocabulary. Borrowed as view().
    [[nodiscard]] const stxlib::Utf8String& utf8() const& noexcept { return text_; }
    const stxlib::Utf8String& utf8() const&& = delete;

    // ---- comparisons (bytewise, as std::string compares) -----------------------
    // Each standard operand is also accepted on the left (C++20 reverses ==).

    [[nodiscard]] friend bool operator==(const String& left, const String& right) noexcept {
        const bool equal = left.view() == right.view();
        return equal;
    }
    [[nodiscard]] friend bool operator==(const String& left, std::string_view right) noexcept {
        const bool equal = left.view() == right;
        return equal;
    }
    [[nodiscard]] friend bool operator==(const String& left, const std::string& right) noexcept {
        const bool equal = left.view() == std::string_view(right);
        return equal;
    }
    // A null pointer equals no String.
    [[nodiscard]] friend bool operator==(const String& left, const char* right) noexcept {
        const bool equal = right != nullptr && left.view() == std::string_view(right);
        return equal;
    }
    // No operator!= is declared: C++20 rewrites `a != b` as !(a == b), with
    // the operands in either order. Declaring one would stop that rewriting
    // (a matching operator!= turns the reversed == off, P2468), and
    // `std_text != string` would no longer compile.
    // Ordering, for a String held as a map key or sorted (DockPanelId).
    [[nodiscard]] friend bool operator<(const String& left, const String& right) noexcept {
        const bool before = left.view() < right.view();
        return before;
    }

    // ---- joining with standard text: a std::string ---------------------------

    [[nodiscard]] friend std::string operator+(const std::string& left, const String& right) {
        std::string joined(left);
        joined.append(right.view());
        return joined;
    }
    [[nodiscard]] friend std::string operator+(std::string&& left, const String& right) {
        std::string joined(static_cast<std::string&&>(left));
        joined.append(right.view());
        return joined;
    }
    // A null pointer joins as empty text, here and below.
    [[nodiscard]] friend std::string operator+(const char* left, const String& right) {
        std::string joined = left != nullptr ? std::string(left) : std::string{};
        joined.append(right.view());
        return joined;
    }
    [[nodiscard]] friend std::string operator+(const String& left, const std::string& right) {
        std::string joined(left.view());
        joined.append(right);
        return joined;
    }
    [[nodiscard]] friend std::string operator+(const String& left, const char* right) {
        std::string joined(left.view());
        joined.append(right != nullptr ? right : "");
        return joined;
    }
    [[nodiscard]] friend std::string operator+(const String& left, const String& right) {
        std::string joined(left.view());
        joined.append(right.view());
        return joined;
    }

private:
    explicit String(stxlib::Utf8String&& text) noexcept : text_(static_cast<stxlib::Utf8String&&>(text)) {}

    stxlib::Utf8String text_{};
};

} // namespace gui_forms

// String's reported copy is its clone(), so stxlib::Optional<String>::clone()
// reports exhaustion as a value (stxlib/fallible_copy.hpp).
template <>
struct stxlib::FallibleCopy<gui_forms::String> {
    static constexpr bool declared = true;
    [[nodiscard]] static stxlib::OperationResult<gui_forms::String> copy(const gui_forms::String& source) noexcept {
        stxlib::OperationResult<gui_forms::String> result = source.clone();
        return result;
    }
};
