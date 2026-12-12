#include "gui_forms/controls/auto_complete.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "gui_forms/text.hpp"
#include "../../../../core/failure/proven_calls.hpp"
#include "gui_forms/detail/storage_growth.hpp"

#include <cstddef>
#include <stdexcept>
#include <utility>

namespace gui_forms {
namespace {

unsigned char folded(unsigned char byte) noexcept {
    const bool upper = byte >= 'A' && byte <= 'Z';
    const unsigned char result = upper ? static_cast<unsigned char>(byte - 'A' + 'a') : byte;
    return result;
}

// Whether `pattern` occurs in `candidate` at byte `offset`; the caller has
// checked that it fits. The comparison is chosen once: exact bytes, or
// bytes with ASCII letters folded.
bool matches_at(std::string_view candidate, std::size_t offset, std::string_view pattern,
                bool case_sensitive) noexcept {
    const std::string_view window = text_slice(candidate, offset, pattern.size());
    if (case_sensitive) {
        const bool result = window == pattern;
        return result;
    }
    for (std::size_t index = 0U; index < pattern.size(); ++index) {
        const unsigned char left = static_cast<unsigned char>(window[index]);
        const unsigned char right = static_cast<unsigned char>(pattern[index]);
        if (folded(left) != folded(right)) {
            return false;
        }
    }
    return true;
}

void require_utf8(std::string_view value) {
    if (!validate_utf8(value).valid()) {
        throw std::invalid_argument("AutoCompleteStringCollection items must be valid UTF-8");
    }
}

} // namespace

stxlib::Optional<HostAutoCompleteSource> host_auto_complete_source(AutoCompleteSource source) noexcept {
    switch (source) {
    case AutoCompleteSource::none:
    case AutoCompleteSource::custom_source:
    case AutoCompleteSource::list_items:
        return stxlib::Optional<HostAutoCompleteSource>::none();
    case AutoCompleteSource::file_system:
        return stxlib::Optional<HostAutoCompleteSource>::of(HostAutoCompleteSource::file_system);
    case AutoCompleteSource::file_system_directories:
        return stxlib::Optional<HostAutoCompleteSource>::of(HostAutoCompleteSource::file_system_directories);
    case AutoCompleteSource::history_list:
        return stxlib::Optional<HostAutoCompleteSource>::of(HostAutoCompleteSource::history_list);
    case AutoCompleteSource::recently_used_list:
        return stxlib::Optional<HostAutoCompleteSource>::of(HostAutoCompleteSource::recently_used_list);
    case AutoCompleteSource::all_url:
        return stxlib::Optional<HostAutoCompleteSource>::of(HostAutoCompleteSource::all_url);
    case AutoCompleteSource::all_system_sources:
        return stxlib::Optional<HostAutoCompleteSource>::of(HostAutoCompleteSource::all_system_sources);
    }
    return stxlib::Optional<HostAutoCompleteSource>::none();
}

stxlib::Optional<std::size_t> find_text_match(std::string_view candidate, std::string_view pattern,
                                              TextMatchMode mode, bool case_sensitive) noexcept {
    if (pattern.empty() || pattern.size() > candidate.size()) {
        return stxlib::Optional<std::size_t>::none();
    }
    if (mode == TextMatchMode::prefix) {
        if (matches_at(candidate, 0U, pattern, case_sensitive)) {
            return stxlib::Optional<std::size_t>::of(0U);
        }
        return stxlib::Optional<std::size_t>::none();
    }
    // The last offset at which the whole pattern still fits.
    const std::size_t last = candidate.size() - pattern.size();
    for (std::size_t offset = 0U; offset <= last; ++offset) {
        if (matches_at(candidate, offset, pattern, case_sensitive)) {
            return stxlib::Optional<std::size_t>::of(offset);
        }
    }
    return stxlib::Optional<std::size_t>::none();
}

const std::string& AutoCompleteStringCollection::at(std::size_t index) const {
    if (index >= items_.size()) {
        throw std::out_of_range("AutoCompleteStringCollection index is past the end");
    }
    return items_[index];
}

bool AutoCompleteStringCollection::contains(std::string_view value) const noexcept {
    const bool result = index_of(value).present();
    return result;
}

stxlib::Optional<std::size_t> AutoCompleteStringCollection::index_of(std::string_view value) const noexcept {
    for (std::size_t index = 0U; index < items_.size(); ++index) {
        if (items_[index] == value) {
            return stxlib::Optional<std::size_t>::of(index);
        }
    }
    return stxlib::Optional<std::size_t>::none();
}

std::size_t AutoCompleteStringCollection::add(std::string value) {
    require_utf8(value);
    items_.push_back(std::move(value));
    const std::size_t index = items_.size() - 1U;
    gui_forms::detail::call_out_last(changed_);
    return index;
}

void AutoCompleteStringCollection::add_range(std::vector<std::string> values) {
    for (const std::string& value : values) {
        require_utf8(value);
    }
    if (values.empty()) {
        return;
    }
    detail::reserve_more(items_, values.size());
    for (std::string& value : values) {
        items_.push_back(std::move(value));
    }
    gui_forms::detail::call_out_last(changed_);
}

void AutoCompleteStringCollection::insert(std::size_t index, std::string value) {
    if (index > items_.size()) {
        throw std::out_of_range("AutoCompleteStringCollection insertion index is past the end");
    }
    require_utf8(value);
    items_.insert(items_.begin() + static_cast<std::ptrdiff_t>(index), std::move(value));
    gui_forms::detail::call_out_last(changed_);
}

void AutoCompleteStringCollection::set(std::size_t index, std::string value) {
    if (index >= items_.size()) {
        throw std::out_of_range("AutoCompleteStringCollection index is past the end");
    }
    require_utf8(value);
    items_[index] = std::move(value);
    gui_forms::detail::call_out_last(changed_);
}

bool AutoCompleteStringCollection::remove(std::string_view value) {
    const stxlib::Optional<std::size_t> held = index_of(value);
    const std::size_t* const found = held.value();
    if (found == nullptr) {
        return false;
    }
    items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(*found));
    gui_forms::detail::call_out_last(changed_);
    return true;
}

void AutoCompleteStringCollection::remove_at(std::size_t index) {
    if (index >= items_.size()) {
        throw std::out_of_range("AutoCompleteStringCollection index is past the end");
    }
    items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(index));
    gui_forms::detail::call_out_last(changed_);
}

void AutoCompleteStringCollection::clear() {
    if (items_.empty()) {
        return;
    }
    items_.clear();
    gui_forms::detail::call_out_last(changed_);
}

} // namespace gui_forms
