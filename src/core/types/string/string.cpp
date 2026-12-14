#include "gui_forms/types/string/string.hpp"

#include "../../../platform/stxlib_bridge.hpp"

#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>

#include <stxlib/error.hpp>
#include <stxlib/fail_fast.hpp>
#include <stxlib/result.hpp>
#include <stxlib/text.hpp>

namespace gui_forms {
namespace {

// Standard text as Utf8String for the implicit constructors: ill-formed
// UTF-8 throws std::invalid_argument (the constructors' contract); an
// allocation refused fails fast, as Utf8String's own copy does.
stxlib::Utf8String checked_copy(const std::string_view text) {
    stxlib::OperationResult<stxlib::Utf8String> copied = platform::stxlib_text_copy(text);
    const stxlib::ErrorRecord* const failure = copied.error();
    if (failure != nullptr && (*failure).kind() == stxlib::ErrorKind::invalid_argument) {
        throw std::invalid_argument("gui_forms::String requires well-formed UTF-8");
    }
    stxlib::Utf8String result =
        stxlib::take_or_fail_fast(static_cast<stxlib::OperationResult<stxlib::Utf8String>&&>(copied));
    return result;
}

} // namespace

String::String(const char* const text)
    : text_(checked_copy(text != nullptr ? std::string_view(text) : std::string_view{})) {}

String::String(const std::string_view text) : text_(checked_copy(text)) {}

String::String(const std::string& text) : text_(checked_copy(std::string_view(text))) {}

stxlib::OperationResult<String> String::copy_of(const std::string_view text) noexcept {
    stxlib::OperationResult<stxlib::Utf8String> copied = platform::stxlib_text_copy(text);
    const stxlib::ErrorRecord* const failure = copied.error();
    if (failure != nullptr) {
        return stxlib::OperationResult<String>::failure(*failure);
    }
    String made(static_cast<stxlib::OperationResult<stxlib::Utf8String>&&>(copied).take_value());
    return stxlib::OperationResult<String>::success(static_cast<String&&>(made));
}

stxlib::OperationResult<String> String::clone() const noexcept {
    stxlib::OperationResult<stxlib::Utf8String> copied = text_.copy();
    const stxlib::ErrorRecord* const failure = copied.error();
    if (failure != nullptr) {
        return stxlib::OperationResult<String>::failure(*failure);
    }
    String made(static_cast<stxlib::OperationResult<stxlib::Utf8String>&&>(copied).take_value());
    return stxlib::OperationResult<String>::success(static_cast<String&&>(made));
}

std::size_t String::size() const noexcept {
    const std::size_t result = static_cast<std::size_t>(text_.count());
    return result;
}

bool String::empty() const noexcept {
    const bool result = text_.empty();
    return result;
}

std::string_view String::view() const& noexcept {
    const std::string_view result = platform::standard_text(text_.view());
    return result;
}

String::operator std::string_view() const& noexcept {
    const std::string_view result = view();
    return result;
}

const char* String::data() const& noexcept {
    const char* const result = text_.c_text();
    return result;
}

const char* String::c_str() const& noexcept {
    const char* const result = text_.c_text();
    return result;
}

std::string String::to_std_string() const {
    std::string result(view());
    return result;
}

String::operator std::string() const {
    std::string result = to_std_string();
    return result;
}

} // namespace gui_forms
