// Generated from manifests/abi/gf_abi.json by `python3 tools/abi_bindings.py cpp`. Do not edit.
//
// Header-only C++ wrappers of the GUI.Forms C ABI (gf_abi.h). Each table is a
// class made by negotiation; each method calls exactly one slot, with the
// slot's own signature, and answers GF_STATUS_UNSUPPORTED_VERSION for a slot
// the library did not serve. The wrappers add no second contract: statuses,
// ownership and threading are gf_abi.h's.
#pragma once
#include "gui_forms/c/gf_c_shield_begin.h"

#include "gui_forms/c/gf_abi.h"

namespace gui_forms::abi {

// gf_runtime_table, negotiated as GF_TABLE_RUNTIME.
class RuntimeTable {
public:
    RuntimeTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(RuntimeTable& output) noexcept {
        gf_runtime_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_RUNTIME, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = RuntimeTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static RuntimeTable adopt(const gf_runtime_table& adopted_table) noexcept {
        RuntimeTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_runtime_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status version(gf_abi_version_info* info) const noexcept {
        if (table_.struct_size < 16u || table_.version == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.version(info);
        return called;
    }

    [[nodiscard]] gf_status error_detail(gf_error_detail* detail, char* message_buffer, uint64_t message_capacity,
                                         uint64_t* message_required) const noexcept {
        if (table_.struct_size < 24u || table_.error_detail == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.error_detail(detail, message_buffer, message_capacity, message_required);
        return called;
    }

    [[nodiscard]] gf_status clear_error() const noexcept {
        if (table_.struct_size < 32u || table_.clear_error == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.clear_error();
        return called;
    }

    [[nodiscard]] gf_status splashscreen_show(const gf_splashscreen_options* options,
                                              gf_splashscreen* splashscreen) const noexcept {
        if (table_.struct_size < 40u || table_.splashscreen_show == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.splashscreen_show(options, splashscreen);
        return called;
    }

    [[nodiscard]] gf_status splashscreen_set_status(gf_splashscreen splashscreen, gf_utf8_view status) const noexcept {
        if (table_.struct_size < 48u || table_.splashscreen_set_status == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.splashscreen_set_status(splashscreen, status);
        return called;
    }

    [[nodiscard]] gf_status splashscreen_set_progress(gf_splashscreen splashscreen, uint32_t show_progress,
                                                      double progress) const noexcept {
        if (table_.struct_size < 56u || table_.splashscreen_set_progress == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.splashscreen_set_progress(splashscreen, show_progress, progress);
        return called;
    }

    [[nodiscard]] gf_status splashscreen_close(gf_splashscreen splashscreen) const noexcept {
        if (table_.struct_size < 64u || table_.splashscreen_close == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.splashscreen_close(splashscreen);
        return called;
    }

    [[nodiscard]] gf_status splashscreen_state(gf_splashscreen splashscreen,
                                               gf_splashscreen_state* state) const noexcept {
        if (table_.struct_size < 72u || table_.splashscreen_state == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.splashscreen_state(splashscreen, state);
        return called;
    }

private:
    gf_runtime_table table_;
};

// gf_objects_table, negotiated as GF_TABLE_OBJECTS.
class ObjectsTable {
public:
    ObjectsTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(ObjectsTable& output) noexcept {
        gf_objects_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_OBJECTS, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = ObjectsTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static ObjectsTable adopt(const gf_objects_table& adopted_table) noexcept {
        ObjectsTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_objects_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status create(gf_utf8_view type_name, gf_utf8_view stable_id, gf_object* object) const noexcept {
        if (table_.struct_size < 16u || table_.create == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.create(type_name, stable_id, object);
        return called;
    }

    [[nodiscard]] gf_status retain(gf_object object) const noexcept {
        if (table_.struct_size < 24u || table_.retain == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.retain(object);
        return called;
    }

    [[nodiscard]] gf_status release(gf_object object) const noexcept {
        if (table_.struct_size < 32u || table_.release == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.release(object);
        return called;
    }

    [[nodiscard]] gf_status dispose(gf_object object) const noexcept {
        if (table_.struct_size < 40u || table_.dispose == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.dispose(object);
        return called;
    }

    [[nodiscard]] gf_status state(gf_object object, gf_object_state* state) const noexcept {
        if (table_.struct_size < 48u || table_.state == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.state(object, state);
        return called;
    }

    [[nodiscard]] gf_status type_id(gf_object object, char* buffer, uint64_t capacity,
                                    uint64_t* required) const noexcept {
        if (table_.struct_size < 56u || table_.type_id == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.type_id(object, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status stable_id(gf_object object, char* buffer, uint64_t capacity,
                                      uint64_t* required) const noexcept {
        if (table_.struct_size < 64u || table_.stable_id == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.stable_id(object, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status insert_child(gf_object parent, gf_object child, uint64_t index) const noexcept {
        if (table_.struct_size < 72u || table_.insert_child == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.insert_child(parent, child, index);
        return called;
    }

    [[nodiscard]] gf_status remove_child(gf_object parent, gf_object child) const noexcept {
        if (table_.struct_size < 80u || table_.remove_child == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.remove_child(parent, child);
        return called;
    }

    [[nodiscard]] gf_status child_count(gf_object parent, uint64_t* count) const noexcept {
        if (table_.struct_size < 88u || table_.child_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.child_count(parent, count);
        return called;
    }

    [[nodiscard]] gf_status child_at(gf_object parent, uint64_t index, gf_object* child) const noexcept {
        if (table_.struct_size < 96u || table_.child_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.child_at(parent, index, child);
        return called;
    }

    [[nodiscard]] gf_status parent(gf_object object, gf_object* parent) const noexcept {
        if (table_.struct_size < 104u || table_.parent == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.parent(object, parent);
        return called;
    }

    [[nodiscard]] gf_status create_with(gf_utf8_view type_name, gf_utf8_view stable_id,
                                        const gf_create_arguments* arguments, gf_object* object) const noexcept {
        if (table_.struct_size < 112u || table_.create_with == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.create_with(type_name, stable_id, arguments, object);
        return called;
    }

private:
    gf_objects_table table_;
};

// gf_properties_table, negotiated as GF_TABLE_PROPERTIES.
class PropertiesTable {
public:
    PropertiesTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(PropertiesTable& output) noexcept {
        gf_properties_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_PROPERTIES, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = PropertiesTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static PropertiesTable adopt(const gf_properties_table& adopted_table) noexcept {
        PropertiesTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_properties_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status get(gf_object object, gf_utf8_view name, gf_value* value, char* text_buffer,
                                uint64_t text_capacity, uint64_t* text_required) const noexcept {
        if (table_.struct_size < 16u || table_.get == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.get(object, name, value, text_buffer, text_capacity, text_required);
        return called;
    }

    [[nodiscard]] gf_status set(gf_object object, gf_utf8_view name, const gf_value* value) const noexcept {
        if (table_.struct_size < 24u || table_.set == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set(object, name, value);
        return called;
    }

    [[nodiscard]] gf_status reset(gf_object object, gf_utf8_view name) const noexcept {
        if (table_.struct_size < 32u || table_.reset == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.reset(object, name);
        return called;
    }

    [[nodiscard]] gf_status element_at(gf_object object, gf_utf8_view name, uint64_t index, gf_value* value,
                                       char* text_buffer, uint64_t text_capacity,
                                       uint64_t* text_required) const noexcept {
        if (table_.struct_size < 40u || table_.element_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.element_at(object, name, index, value, text_buffer, text_capacity,
                                                   text_required);
        return called;
    }

    [[nodiscard]] gf_status read_elements(gf_object object, gf_utf8_view name, uint64_t first, uint64_t count,
                                          gf_value* values, char* text_buffer, uint64_t text_capacity,
                                          uint64_t* text_required) const noexcept {
        if (table_.struct_size < 48u || table_.read_elements == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.read_elements(object, name, first, count, values, text_buffer, text_capacity,
                                                      text_required);
        return called;
    }

    [[nodiscard]] gf_status get_at(gf_object object, uint64_t index, gf_value* value, char* text_buffer,
                                   uint64_t text_capacity, uint64_t* text_required) const noexcept {
        if (table_.struct_size < 56u || table_.get_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.get_at(object, index, value, text_buffer, text_capacity, text_required);
        return called;
    }

    [[nodiscard]] gf_status set_at(gf_object object, uint64_t index, const gf_value* value) const noexcept {
        if (table_.struct_size < 64u || table_.set_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_at(object, index, value);
        return called;
    }

private:
    gf_properties_table table_;
};

// gf_events_table, negotiated as GF_TABLE_EVENTS.
class EventsTable {
public:
    EventsTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(EventsTable& output) noexcept {
        gf_events_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_EVENTS, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = EventsTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static EventsTable adopt(const gf_events_table& adopted_table) noexcept {
        EventsTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_events_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status subscribe(gf_object source, gf_utf8_view interaction, const gf_callback* callback,
                                      gf_subscription* subscription) const noexcept {
        if (table_.struct_size < 16u || table_.subscribe == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.subscribe(source, interaction, callback, subscription);
        return called;
    }

    [[nodiscard]] gf_status subscribe_property(gf_object source, gf_utf8_view property, const gf_callback* callback,
                                               gf_subscription* subscription) const noexcept {
        if (table_.struct_size < 24u || table_.subscribe_property == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.subscribe_property(source, property, callback, subscription);
        return called;
    }

    [[nodiscard]] gf_status disconnect(gf_subscription subscription) const noexcept {
        if (table_.struct_size < 32u || table_.disconnect == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.disconnect(subscription);
        return called;
    }

    [[nodiscard]] gf_status write_field(gf_event* event, uint64_t field, const gf_value* value) const noexcept {
        if (table_.struct_size < 40u || table_.write_field == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.write_field(event, field, value);
        return called;
    }

    [[nodiscard]] gf_status field_element(const gf_event* event, uint64_t field, uint64_t index,
                                          gf_value* element) const noexcept {
        if (table_.struct_size < 48u || table_.field_element == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.field_element(event, field, index, element);
        return called;
    }

private:
    gf_events_table table_;
};

// gf_dispatch_table, negotiated as GF_TABLE_DISPATCH.
class DispatchTable {
public:
    DispatchTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(DispatchTable& output) noexcept {
        gf_dispatch_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_DISPATCH, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = DispatchTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static DispatchTable adopt(const gf_dispatch_table& adopted_table) noexcept {
        DispatchTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_dispatch_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status begin_invoke(gf_object target, const gf_callback* callback) const noexcept {
        if (table_.struct_size < 16u || table_.begin_invoke == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.begin_invoke(target, callback);
        return called;
    }

    [[nodiscard]] gf_status run_pending(uint64_t* invoked) const noexcept {
        if (table_.struct_size < 24u || table_.run_pending == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.run_pending(invoked);
        return called;
    }

    [[nodiscard]] gf_status callback_failed(gf_callback_failure* failure) const noexcept {
        if (table_.struct_size < 32u || table_.callback_failed == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.callback_failed(failure);
        return called;
    }

    [[nodiscard]] gf_status take_callback_failure(const void* owner, void** exception,
                                                  uint64_t* report) const noexcept {
        if (table_.struct_size < 40u || table_.take_callback_failure == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.take_callback_failure(owner, exception, report);
        return called;
    }

    [[nodiscard]] gf_status write_failure_report(uint64_t report) const noexcept {
        if (table_.struct_size < 48u || table_.write_failure_report == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.write_failure_report(report);
        return called;
    }

    [[nodiscard]] gf_status failure_route(gf_failure_route* route) const noexcept {
        if (table_.struct_size < 56u || table_.failure_route == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.failure_route(route);
        return called;
    }

private:
    gf_dispatch_table table_;
};

// gf_windows_table, negotiated as GF_TABLE_WINDOWS.
class WindowsTable {
public:
    WindowsTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(WindowsTable& output) noexcept {
        gf_windows_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_WINDOWS, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = WindowsTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static WindowsTable adopt(const gf_windows_table& adopted_table) noexcept {
        WindowsTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_windows_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status run(gf_object window_or_root, const gf_run_options* options) const noexcept {
        if (table_.struct_size < 16u || table_.run == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.run(window_or_root, options);
        return called;
    }

    [[nodiscard]] gf_status request_close(gf_object window_or_root) const noexcept {
        if (table_.struct_size < 24u || table_.request_close == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.request_close(window_or_root);
        return called;
    }

    [[nodiscard]] gf_status create(gf_object root, gf_object* window) const noexcept {
        if (table_.struct_size < 32u || table_.create == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.create(root, window);
        return called;
    }

    [[nodiscard]] gf_status interaction_count(uint64_t* count) const noexcept {
        if (table_.struct_size < 40u || table_.interaction_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.interaction_count(count);
        return called;
    }

    [[nodiscard]] gf_status interaction_at(uint64_t interaction, gf_schema_interaction* record) const noexcept {
        if (table_.struct_size < 48u || table_.interaction_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.interaction_at(interaction, record);
        return called;
    }

    [[nodiscard]] gf_status request_help(gf_object window, uint32_t* handled) const noexcept {
        if (table_.struct_size < 56u || table_.request_help == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.request_help(window, handled);
        return called;
    }

    [[nodiscard]] gf_status key_state(gf_object window, uint32_t physical_key, uint32_t* down) const noexcept {
        if (table_.struct_size < 64u || table_.key_state == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.key_state(window, physical_key, down);
        return called;
    }

    [[nodiscard]] gf_status show_modal(gf_object root, const gf_owned_window_options* options,
                                       gf_dialog_result_code* result) const noexcept {
        if (table_.struct_size < 72u || table_.show_modal == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.show_modal(root, options, result);
        return called;
    }

    [[nodiscard]] gf_status show_owned(gf_object root, const gf_owned_window_options* options) const noexcept {
        if (table_.struct_size < 80u || table_.show_owned == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.show_owned(root, options);
        return called;
    }

    [[nodiscard]] gf_status window_properties(gf_object window, gf_window_property_flags* supported,
                                              gf_window_property_flags* applied) const noexcept {
        if (table_.struct_size < 88u || table_.window_properties == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.window_properties(window, supported, applied);
        return called;
    }

    [[nodiscard]] gf_status focused_control(gf_object window_or_root, gf_object* control) const noexcept {
        if (table_.struct_size < 96u || table_.focused_control == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.focused_control(window_or_root, control);
        return called;
    }

    [[nodiscard]] gf_status declare_band(gf_object window, const gf_window_band_options* options) const noexcept {
        if (table_.struct_size < 104u || table_.declare_band == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.declare_band(window, options);
        return called;
    }

    [[nodiscard]] gf_status undeclare_band(gf_object window) const noexcept {
        if (table_.struct_size < 112u || table_.undeclare_band == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.undeclare_band(window);
        return called;
    }

    [[nodiscard]] gf_status set_band_appearance(gf_object window,
                                                const gf_window_band_appearance* appearance) const noexcept {
        if (table_.struct_size < 120u || table_.set_band_appearance == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_band_appearance(window, appearance);
        return called;
    }

    [[nodiscard]] gf_status band_report(gf_object window, gf_window_band_report* report) const noexcept {
        if (table_.struct_size < 128u || table_.band_report == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.band_report(window, report);
        return called;
    }

    [[nodiscard]] gf_status set_corner_preference(gf_object window,
                                                  gf_window_corner_preference preference) const noexcept {
        if (table_.struct_size < 136u || table_.set_corner_preference == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_corner_preference(window, preference);
        return called;
    }

    [[nodiscard]] gf_status content_rect(gf_object window, gf_logical_rect* rect) const noexcept {
        if (table_.struct_size < 144u || table_.content_rect == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.content_rect(window, rect);
        return called;
    }

    [[nodiscard]] gf_status shaping(gf_object window, gf_window_shaping* report) const noexcept {
        if (table_.struct_size < 152u || table_.shaping == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.shaping(window, report);
        return called;
    }

    [[nodiscard]] gf_status pointer_location(gf_object window_or_control, gf_logical_point* location,
                                             gf_logical_point* window_position, uint32_t* inside) const noexcept {
        if (table_.struct_size < 160u || table_.pointer_location == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.pointer_location(window_or_control, location, window_position, inside);
        return called;
    }

    [[nodiscard]] gf_status show_business_card(gf_object window_or_root, uint32_t* shown) const noexcept {
        if (table_.struct_size < 168u || table_.show_business_card == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.show_business_card(window_or_root, shown);
        return called;
    }

    [[nodiscard]] gf_status set_mdi_container(gf_object window_or_root, uint32_t container) const noexcept {
        if (table_.struct_size < 176u || table_.set_mdi_container == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_mdi_container(window_or_root, container);
        return called;
    }

    [[nodiscard]] gf_status mdi_container(gf_object window_or_root, uint32_t* container) const noexcept {
        if (table_.struct_size < 184u || table_.mdi_container == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.mdi_container(window_or_root, container);
        return called;
    }

    [[nodiscard]] gf_status mdi_child_count(gf_object window_or_root, uint64_t* count) const noexcept {
        if (table_.struct_size < 192u || table_.mdi_child_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.mdi_child_count(window_or_root, count);
        return called;
    }

    [[nodiscard]] gf_status mdi_child_at(gf_object window_or_root, uint64_t index, char* buffer, uint64_t capacity,
                                         uint64_t* required) const noexcept {
        if (table_.struct_size < 200u || table_.mdi_child_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.mdi_child_at(window_or_root, index, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status active_mdi_child(gf_object window_or_root, char* buffer, uint64_t capacity,
                                             uint64_t* required) const noexcept {
        if (table_.struct_size < 208u || table_.active_mdi_child == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.active_mdi_child(window_or_root, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status activate_mdi_child(gf_object window_or_root, gf_utf8_view child,
                                               uint32_t* activated) const noexcept {
        if (table_.struct_size < 216u || table_.activate_mdi_child == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.activate_mdi_child(window_or_root, child, activated);
        return called;
    }

    [[nodiscard]] gf_status layout_mdi(gf_object window_or_root, gf_mdi_layout layout,
                                       uint32_t* arranged) const noexcept {
        if (table_.struct_size < 224u || table_.layout_mdi == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.layout_mdi(window_or_root, layout, arranged);
        return called;
    }

    [[nodiscard]] gf_status set_mdi_children_minimized_anchor_bottom(gf_object window_or_root,
                                                                     uint32_t bottom) const noexcept {
        if (table_.struct_size < 232u || table_.set_mdi_children_minimized_anchor_bottom == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_mdi_children_minimized_anchor_bottom(window_or_root, bottom);
        return called;
    }

    [[nodiscard]] gf_status mdi_children_minimized_anchor_bottom(gf_object window_or_root,
                                                                 uint32_t* bottom) const noexcept {
        if (table_.struct_size < 240u || table_.mdi_children_minimized_anchor_bottom == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.mdi_children_minimized_anchor_bottom(window_or_root, bottom);
        return called;
    }

    [[nodiscard]] gf_status set_main_menu_strip(gf_object window_or_root, gf_object strip) const noexcept {
        if (table_.struct_size < 248u || table_.set_main_menu_strip == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_main_menu_strip(window_or_root, strip);
        return called;
    }

    [[nodiscard]] gf_status main_menu_strip(gf_object window_or_root, gf_object* strip) const noexcept {
        if (table_.struct_size < 256u || table_.main_menu_strip == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.main_menu_strip(window_or_root, strip);
        return called;
    }

    [[nodiscard]] gf_status overflow_records(gf_object window_or_root, gf_overflow_record* records, uint64_t capacity,
                                             uint64_t* required, char* text_buffer, uint64_t text_capacity,
                                             uint64_t* text_required) const noexcept {
        if (table_.struct_size < 264u || table_.overflow_records == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.overflow_records(window_or_root, records, capacity, required, text_buffer,
                                                         text_capacity, text_required);
        return called;
    }

    [[nodiscard]] gf_status unanswered_overflow_count(gf_object window_or_root, uint64_t* count) const noexcept {
        if (table_.struct_size < 272u || table_.unanswered_overflow_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.unanswered_overflow_count(window_or_root, count);
        return called;
    }

    [[nodiscard]] gf_status safe_insets(gf_object window_or_root, gf_logical_insets* insets) const noexcept {
        if (table_.struct_size < 280u || table_.safe_insets == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.safe_insets(window_or_root, insets);
        return called;
    }

    [[nodiscard]] gf_status lifecycle(gf_object window, gf_window_lifecycle* lifecycle) const noexcept {
        if (table_.struct_size < 288u || table_.lifecycle == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.lifecycle(window, lifecycle);
        return called;
    }

private:
    gf_windows_table table_;
};

// gf_schema_table, negotiated as GF_TABLE_SCHEMA.
class SchemaTable {
public:
    SchemaTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(SchemaTable& output) noexcept {
        gf_schema_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_SCHEMA, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = SchemaTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static SchemaTable adopt(const gf_schema_table& adopted_table) noexcept {
        SchemaTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_schema_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status vocabulary_count(gf_schema_vocabulary vocabulary, uint64_t* count) const noexcept {
        if (table_.struct_size < 16u || table_.vocabulary_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.vocabulary_count(vocabulary, count);
        return called;
    }

    [[nodiscard]] gf_status vocabulary_at(gf_schema_vocabulary vocabulary, uint64_t index,
                                          gf_utf8_view* name) const noexcept {
        if (table_.struct_size < 24u || table_.vocabulary_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.vocabulary_at(vocabulary, index, name);
        return called;
    }

    [[nodiscard]] gf_status type_count(uint64_t* count) const noexcept {
        if (table_.struct_size < 32u || table_.type_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.type_count(count);
        return called;
    }

    [[nodiscard]] gf_status find_type(gf_utf8_view name, uint64_t* type) const noexcept {
        if (table_.struct_size < 40u || table_.find_type == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.find_type(name, type);
        return called;
    }

    [[nodiscard]] gf_status type_at(uint64_t type, gf_schema_type* record) const noexcept {
        if (table_.struct_size < 48u || table_.type_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.type_at(type, record);
        return called;
    }

    [[nodiscard]] gf_status item_system_at(uint64_t type, uint64_t system,
                                           gf_schema_item_system* record) const noexcept {
        if (table_.struct_size < 56u || table_.item_system_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.item_system_at(type, system, record);
        return called;
    }

    [[nodiscard]] gf_status part_at(uint64_t type, uint64_t system, uint64_t part,
                                    gf_schema_part* record) const noexcept {
        if (table_.struct_size < 64u || table_.part_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.part_at(type, system, part, record);
        return called;
    }

    [[nodiscard]] gf_status state_at(uint64_t type, uint64_t system, uint64_t part, uint64_t state,
                                     gf_utf8_view* name) const noexcept {
        if (table_.struct_size < 72u || table_.state_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.state_at(type, system, part, state, name);
        return called;
    }

    [[nodiscard]] gf_status custom_state_at(uint64_t type, uint64_t system, uint64_t state,
                                            gf_utf8_view* name) const noexcept {
        if (table_.struct_size < 80u || table_.custom_state_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.custom_state_at(type, system, state, name);
        return called;
    }

    [[nodiscard]] gf_status property_at(uint64_t type, uint64_t property, gf_schema_property* record) const noexcept {
        if (table_.struct_size < 88u || table_.property_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.property_at(type, property, record);
        return called;
    }

    [[nodiscard]] gf_status choice_at(uint64_t type, uint64_t property, uint64_t choice,
                                      gf_schema_choice* record) const noexcept {
        if (table_.struct_size < 96u || table_.choice_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.choice_at(type, property, choice, record);
        return called;
    }

    [[nodiscard]] gf_status interaction_at(uint64_t type, uint64_t interaction,
                                           gf_schema_interaction* record) const noexcept {
        if (table_.struct_size < 104u || table_.interaction_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.interaction_at(type, interaction, record);
        return called;
    }

    [[nodiscard]] gf_status engine(gf_schema_engine* record) const noexcept {
        if (table_.struct_size < 112u || table_.engine == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.engine(record);
        return called;
    }

    [[nodiscard]] gf_status primitive_at(uint64_t primitive, gf_schema_primitive* record) const noexcept {
        if (table_.struct_size < 120u || table_.primitive_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.primitive_at(primitive, record);
        return called;
    }

    [[nodiscard]] gf_status primitive_name_at(uint64_t primitive, gf_schema_primitive_list list, uint64_t index,
                                              gf_utf8_view* name) const noexcept {
        if (table_.struct_size < 128u || table_.primitive_name_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.primitive_name_at(primitive, list, index, name);
        return called;
    }

    [[nodiscard]] gf_status parameter_at(uint64_t primitive, uint64_t parameter,
                                         gf_schema_parameter* record) const noexcept {
        if (table_.struct_size < 136u || table_.parameter_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.parameter_at(primitive, parameter, record);
        return called;
    }

    [[nodiscard]] gf_status parameter_choice_at(uint64_t primitive, uint64_t parameter, uint64_t choice,
                                                gf_utf8_view* name) const noexcept {
        if (table_.struct_size < 144u || table_.parameter_choice_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.parameter_choice_at(primitive, parameter, choice, name);
        return called;
    }

    [[nodiscard]] gf_status effect_count(uint64_t* count) const noexcept {
        if (table_.struct_size < 152u || table_.effect_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.effect_count(count);
        return called;
    }

    [[nodiscard]] gf_status effect_at(uint64_t effect, gf_schema_effect* record) const noexcept {
        if (table_.struct_size < 160u || table_.effect_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.effect_at(effect, record);
        return called;
    }

    [[nodiscard]] gf_status child_property_count(uint64_t type, uint64_t* count) const noexcept {
        if (table_.struct_size < 168u || table_.child_property_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.child_property_count(type, count);
        return called;
    }

    [[nodiscard]] gf_status child_property_at(uint64_t type, uint64_t property,
                                              gf_schema_property* record) const noexcept {
        if (table_.struct_size < 176u || table_.child_property_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.child_property_at(type, property, record);
        return called;
    }

    [[nodiscard]] gf_status child_choice_at(uint64_t type, uint64_t property, uint64_t choice,
                                            gf_schema_choice* record) const noexcept {
        if (table_.struct_size < 184u || table_.child_choice_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.child_choice_at(type, property, choice, record);
        return called;
    }

    [[nodiscard]] gf_status composite_count(uint64_t* count) const noexcept {
        if (table_.struct_size < 192u || table_.composite_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.composite_count(count);
        return called;
    }

    [[nodiscard]] gf_status composite_at(uint64_t index, gf_schema_composite* record) const noexcept {
        if (table_.struct_size < 200u || table_.composite_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.composite_at(index, record);
        return called;
    }

    [[nodiscard]] gf_status composite_part_at(uint64_t composite, uint64_t part,
                                              gf_schema_part* record) const noexcept {
        if (table_.struct_size < 208u || table_.composite_part_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.composite_part_at(composite, part, record);
        return called;
    }

    [[nodiscard]] gf_status composite_state_at(uint64_t composite, uint64_t part, uint64_t state,
                                               gf_utf8_view* name) const noexcept {
        if (table_.struct_size < 216u || table_.composite_state_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.composite_state_at(composite, part, state, name);
        return called;
    }

    [[nodiscard]] gf_status composite_custom_state_at(uint64_t composite, uint64_t state,
                                                      gf_utf8_view* name) const noexcept {
        if (table_.struct_size < 224u || table_.composite_custom_state_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.composite_custom_state_at(composite, state, name);
        return called;
    }

    [[nodiscard]] gf_status composite_property_at(uint64_t composite, uint64_t property,
                                                  gf_schema_property* record) const noexcept {
        if (table_.struct_size < 232u || table_.composite_property_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.composite_property_at(composite, property, record);
        return called;
    }

    [[nodiscard]] gf_status composite_choice_at(uint64_t composite, uint64_t property, uint64_t choice,
                                                gf_schema_choice* record) const noexcept {
        if (table_.struct_size < 240u || table_.composite_choice_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.composite_choice_at(composite, property, choice, record);
        return called;
    }

    [[nodiscard]] gf_status composite_event_at(uint64_t composite, uint64_t event,
                                               gf_schema_interaction* record) const noexcept {
        if (table_.struct_size < 248u || table_.composite_event_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.composite_event_at(composite, event, record);
        return called;
    }

    [[nodiscard]] gf_status composite_command_at(uint64_t composite, uint64_t command,
                                                 gf_utf8_view* name) const noexcept {
        if (table_.struct_size < 256u || table_.composite_command_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.composite_command_at(composite, command, name);
        return called;
    }

private:
    gf_schema_table table_;
};

// gf_themes_table, negotiated as GF_TABLE_THEMES.
class ThemesTable {
public:
    ThemesTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(ThemesTable& output) noexcept {
        gf_themes_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_THEMES, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = ThemesTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static ThemesTable adopt(const gf_themes_table& adopted_table) noexcept {
        ThemesTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_themes_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status load(const gf_theme_package* package, gf_theme_report* report) const noexcept {
        if (table_.struct_size < 16u || table_.load == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.load(package, report);
        return called;
    }

    [[nodiscard]] gf_status reset() const noexcept {
        if (table_.struct_size < 24u || table_.reset == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.reset();
        return called;
    }

    [[nodiscard]] gf_status install(const gf_theme_package* package, gf_theme_report* report) const noexcept {
        if (table_.struct_size < 32u || table_.install == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.install(package, report);
        return called;
    }

    [[nodiscard]] gf_status remove(gf_utf8_view name, uint32_t* removed) const noexcept {
        if (table_.struct_size < 40u || table_.remove == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.remove(name, removed);
        return called;
    }

    [[nodiscard]] gf_status diagnostic_at(uint64_t index, gf_theme_diagnostic* record) const noexcept {
        if (table_.struct_size < 48u || table_.diagnostic_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.diagnostic_at(index, record);
        return called;
    }

    [[nodiscard]] gf_status diagnostic_text(uint64_t index, gf_theme_diagnostic_text text, char* buffer,
                                            uint64_t capacity, uint64_t* required) const noexcept {
        if (table_.struct_size < 56u || table_.diagnostic_text == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.diagnostic_text(index, text, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status theme_id(char* buffer, uint64_t capacity, uint64_t* required) const noexcept {
        if (table_.struct_size < 64u || table_.theme_id == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.theme_id(buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status publish_value(gf_utf8_view name, double value) const noexcept {
        if (table_.struct_size < 72u || table_.publish_value == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.publish_value(name, value);
        return called;
    }

    [[nodiscard]] gf_status withdraw_value(gf_utf8_view name) const noexcept {
        if (table_.struct_size < 80u || table_.withdraw_value == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.withdraw_value(name);
        return called;
    }

    [[nodiscard]] gf_status published_value(gf_utf8_view name, double* value, uint32_t* present) const noexcept {
        if (table_.struct_size < 88u || table_.published_value == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.published_value(name, value, present);
        return called;
    }

    [[nodiscard]] gf_status load_image(const uint8_t* bytes, uint64_t size, uint64_t* image) const noexcept {
        if (table_.struct_size < 96u || table_.load_image == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.load_image(bytes, size, image);
        return called;
    }

    [[nodiscard]] gf_status remove_image(uint64_t image) const noexcept {
        if (table_.struct_size < 104u || table_.remove_image == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.remove_image(image);
        return called;
    }

    [[nodiscard]] gf_status load_pixels(const uint8_t* pixels, uint32_t width, uint32_t height, uint64_t row_bytes,
                                        uint64_t* image) const noexcept {
        if (table_.struct_size < 112u || table_.load_pixels == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.load_pixels(pixels, width, height, row_bytes, image);
        return called;
    }

    [[nodiscard]] gf_status load_sheet(gf_utf8_view sheet, gf_utf8_view name, gf_theme_report* report) const noexcept {
        if (table_.struct_size < 120u || table_.load_sheet == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.load_sheet(sheet, name, report);
        return called;
    }

    [[nodiscard]] gf_status set_user_theme_policy(gf_user_theme_policy policy) const noexcept {
        if (table_.struct_size < 128u || table_.set_user_theme_policy == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_user_theme_policy(policy);
        return called;
    }

    [[nodiscard]] gf_status theme_request(gf_theme_request_outcome* outcome) const noexcept {
        if (table_.struct_size < 136u || table_.theme_request == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.theme_request(outcome);
        return called;
    }

private:
    gf_themes_table table_;
};

// gf_host_table, negotiated as GF_TABLE_HOST.
class HostTable {
public:
    HostTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(HostTable& output) noexcept {
        gf_host_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_HOST, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = HostTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static HostTable adopt(const gf_host_table& adopted_table) noexcept {
        HostTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_host_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status capabilities(gf_host_capabilities* record) const noexcept {
        if (table_.struct_size < 16u || table_.capabilities == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.capabilities(record);
        return called;
    }

    [[nodiscard]] gf_status platform_name(char* buffer, uint64_t capacity, uint64_t* required) const noexcept {
        if (table_.struct_size < 24u || table_.platform_name == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.platform_name(buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status set_cursor(gf_pointer_cursor cursor) const noexcept {
        if (table_.struct_size < 32u || table_.set_cursor == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_cursor(cursor);
        return called;
    }

    [[nodiscard]] gf_status read_clipboard_text(char* buffer, uint64_t capacity, uint64_t* required) const noexcept {
        if (table_.struct_size < 40u || table_.read_clipboard_text == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.read_clipboard_text(buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status write_clipboard_text(gf_utf8_view text) const noexcept {
        if (table_.struct_size < 48u || table_.write_clipboard_text == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.write_clipboard_text(text);
        return called;
    }

    [[nodiscard]] gf_status show_dialog(const gf_dialog_request* request, gf_dialog_result* result) const noexcept {
        if (table_.struct_size < 56u || table_.show_dialog == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.show_dialog(request, result);
        return called;
    }

    [[nodiscard]] gf_status dialog_path_at(uint64_t index, char* buffer, uint64_t capacity,
                                           uint64_t* required) const noexcept {
        if (table_.struct_size < 64u || table_.dialog_path_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.dialog_path_at(index, buffer, capacity, required);
        return called;
    }

private:
    gf_host_table table_;
};

// gf_diagnostics_table, negotiated as GF_TABLE_DIAGNOSTICS.
class DiagnosticsTable {
public:
    DiagnosticsTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(DiagnosticsTable& output) noexcept {
        gf_diagnostics_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_DIAGNOSTICS, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = DiagnosticsTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static DiagnosticsTable adopt(const gf_diagnostics_table& adopted_table) noexcept {
        DiagnosticsTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_diagnostics_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status shadow_frames(gf_shadow_frame* frames, uint64_t capacity, uint64_t* required,
                                          gf_shadow_stack_info* info) const noexcept {
        if (table_.struct_size < 16u || table_.shadow_frames == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.shadow_frames(frames, capacity, required, info);
        return called;
    }

    [[nodiscard]] gf_status set_invalidation_overlay(uint32_t enabled) const noexcept {
        if (table_.struct_size < 24u || table_.set_invalidation_overlay == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_invalidation_overlay(enabled);
        return called;
    }

    [[nodiscard]] gf_status invalidation_overlay(uint32_t* enabled) const noexcept {
        if (table_.struct_size < 32u || table_.invalidation_overlay == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.invalidation_overlay(enabled);
        return called;
    }

    [[nodiscard]] gf_status failure_snapshot(gf_failure_snapshot* snapshot, gf_shadow_frame* frames,
                                             uint64_t frame_capacity, uint64_t* frames_required, char* message_buffer,
                                             uint64_t message_capacity, uint64_t* message_required) const noexcept {
        if (table_.struct_size < 40u || table_.failure_snapshot == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.failure_snapshot(snapshot, frames, frame_capacity, frames_required,
                                                         message_buffer, message_capacity, message_required);
        return called;
    }

    [[nodiscard]] gf_status clear_failure_snapshot() const noexcept {
        if (table_.struct_size < 48u || table_.clear_failure_snapshot == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.clear_failure_snapshot();
        return called;
    }

    [[nodiscard]] gf_status set_exception_reflection(uint32_t enabled) const noexcept {
        if (table_.struct_size < 56u || table_.set_exception_reflection == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_exception_reflection(enabled);
        return called;
    }

    [[nodiscard]] gf_status exception_reflection(uint32_t* enabled) const noexcept {
        if (table_.struct_size < 64u || table_.exception_reflection == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.exception_reflection(enabled);
        return called;
    }

    [[nodiscard]] gf_status raise_native_exception(gf_utf8_view message) const noexcept {
        if (table_.struct_size < 72u || table_.raise_native_exception == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.raise_native_exception(message);
        return called;
    }

    [[nodiscard]] gf_status failure_detail(gf_failure_detail* detail) const noexcept {
        if (table_.struct_size < 80u || table_.failure_detail == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.failure_detail(detail);
        return called;
    }

    [[nodiscard]] gf_status set_diagnostic_overlay(uint32_t enabled) const noexcept {
        if (table_.struct_size < 88u || table_.set_diagnostic_overlay == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_diagnostic_overlay(enabled);
        return called;
    }

    [[nodiscard]] gf_status toggle_diagnostic_overlay(uint32_t* enabled) const noexcept {
        if (table_.struct_size < 96u || table_.toggle_diagnostic_overlay == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.toggle_diagnostic_overlay(enabled);
        return called;
    }

private:
    gf_diagnostics_table table_;
};

// gf_controls_table, negotiated as GF_TABLE_CONTROLS.
class ControlsTable {
public:
    ControlsTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(ControlsTable& output) noexcept {
        gf_controls_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_CONTROLS, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = ControlsTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static ControlsTable adopt(const gf_controls_table& adopted_table) noexcept {
        ControlsTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_controls_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status suspend_layout(gf_object object) const noexcept {
        if (table_.struct_size < 16u || table_.suspend_layout == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.suspend_layout(object);
        return called;
    }

    [[nodiscard]] gf_status resume_layout(gf_object object, uint32_t perform_layout) const noexcept {
        if (table_.struct_size < 24u || table_.resume_layout == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.resume_layout(object, perform_layout);
        return called;
    }

    [[nodiscard]] gf_status perform_layout(gf_object object) const noexcept {
        if (table_.struct_size < 32u || table_.perform_layout == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.perform_layout(object);
        return called;
    }

    [[nodiscard]] gf_status layout_state(gf_object object, gf_layout_transaction* state) const noexcept {
        if (table_.struct_size < 40u || table_.layout_state == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.layout_state(object, state);
        return called;
    }

    [[nodiscard]] gf_status window_bounds(gf_object object, gf_logical_rect* bounds) const noexcept {
        if (table_.struct_size < 48u || table_.window_bounds == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.window_bounds(object, bounds);
        return called;
    }

    [[nodiscard]] gf_status set_pointer_capture(gf_object object, uint32_t captured) const noexcept {
        if (table_.struct_size < 56u || table_.set_pointer_capture == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_pointer_capture(object, captured);
        return called;
    }

    [[nodiscard]] gf_status pointer_capture(gf_object object, uint32_t* captured) const noexcept {
        if (table_.struct_size < 64u || table_.pointer_capture == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.pointer_capture(object, captured);
        return called;
    }

    [[nodiscard]] gf_status scroll_state(gf_object object, gf_scroll_snapshot* state) const noexcept {
        if (table_.struct_size < 72u || table_.scroll_state == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.scroll_state(object, state);
        return called;
    }

    [[nodiscard]] gf_status set_scroll_axis(gf_object object, gf_scroll_orientation orientation,
                                            const gf_scroll_axis* axis) const noexcept {
        if (table_.struct_size < 80u || table_.set_scroll_axis == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_scroll_axis(object, orientation, axis);
        return called;
    }

    [[nodiscard]] gf_status scroll_into_view(gf_object object, gf_object child) const noexcept {
        if (table_.struct_size < 88u || table_.scroll_into_view == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.scroll_into_view(object, child);
        return called;
    }

    [[nodiscard]] gf_status invalidate(gf_object object, const gf_logical_rect* damage) const noexcept {
        if (table_.struct_size < 96u || table_.invalidate == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.invalidate(object, damage);
        return called;
    }

    [[nodiscard]] gf_status focus(gf_object object, uint32_t* focused) const noexcept {
        if (table_.struct_size < 104u || table_.focus == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.focus(object, focused);
        return called;
    }

    [[nodiscard]] gf_status focus_state(gf_object object, uint32_t* focused, uint32_t* contains_focus) const noexcept {
        if (table_.struct_size < 112u || table_.focus_state == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.focus_state(object, focused, contains_focus);
        return called;
    }

    [[nodiscard]] gf_status request_relative_pointer(gf_object object, const gf_relative_pointer_request* request,
                                                     gf_relative_pointer_grant* grant) const noexcept {
        if (table_.struct_size < 120u || table_.request_relative_pointer == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.request_relative_pointer(object, request, grant);
        return called;
    }

    [[nodiscard]] gf_status release_relative_pointer(gf_object object, uint32_t* released) const noexcept {
        if (table_.struct_size < 128u || table_.release_relative_pointer == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.release_relative_pointer(object, released);
        return called;
    }

    [[nodiscard]] gf_status relative_pointer_state(gf_object object, gf_relative_pointer_state* state) const noexcept {
        if (table_.struct_size < 136u || table_.relative_pointer_state == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.relative_pointer_state(object, state);
        return called;
    }

    [[nodiscard]] gf_status warp_pointer(gf_object object, gf_logical_point position, uint32_t* warped) const noexcept {
        if (table_.struct_size < 144u || table_.warp_pointer == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.warp_pointer(object, position, warped);
        return called;
    }

    [[nodiscard]] gf_status set_pointer_release_regions(gf_object object, const gf_logical_rect* regions,
                                                        uint32_t count) const noexcept {
        if (table_.struct_size < 152u || table_.set_pointer_release_regions == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_pointer_release_regions(object, regions, count);
        return called;
    }

    [[nodiscard]] gf_status set_content_effect(gf_object object, const gf_content_effect* effect) const noexcept {
        if (table_.struct_size < 160u || table_.set_content_effect == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_content_effect(object, effect);
        return called;
    }

    [[nodiscard]] gf_status set_viewport_fit(gf_object object, const gf_viewport_fit* fit) const noexcept {
        if (table_.struct_size < 168u || table_.set_viewport_fit == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_viewport_fit(object, fit);
        return called;
    }

    [[nodiscard]] gf_status viewport_fit(gf_object object, gf_viewport_fit* fit) const noexcept {
        if (table_.struct_size < 176u || table_.viewport_fit == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.viewport_fit(object, fit);
        return called;
    }

private:
    gf_controls_table table_;
};

// gf_text_editing_table, negotiated as GF_TABLE_TEXT_EDITING.
class TextEditingTable {
public:
    TextEditingTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(TextEditingTable& output) noexcept {
        gf_text_editing_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_TEXT_EDITING, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = TextEditingTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static TextEditingTable adopt(const gf_text_editing_table& adopted_table) noexcept {
        TextEditingTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_text_editing_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status select(gf_object object, uint64_t anchor, uint64_t caret) const noexcept {
        if (table_.struct_size < 16u || table_.select == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.select(object, anchor, caret);
        return called;
    }

    [[nodiscard]] gf_status selection(gf_object object, uint64_t* anchor, uint64_t* caret) const noexcept {
        if (table_.struct_size < 24u || table_.selection == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.selection(object, anchor, caret);
        return called;
    }

    [[nodiscard]] gf_status grapheme_boundary(gf_object object, uint64_t position, int32_t direction,
                                              uint64_t* boundary) const noexcept {
        if (table_.struct_size < 32u || table_.grapheme_boundary == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.grapheme_boundary(object, position, direction, boundary);
        return called;
    }

    [[nodiscard]] gf_status replace_range(gf_object object, uint64_t start, uint64_t length, gf_utf8_view replacement,
                                          uint32_t* changed) const noexcept {
        if (table_.struct_size < 40u || table_.replace_range == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.replace_range(object, start, length, replacement, changed);
        return called;
    }

    [[nodiscard]] gf_status undo(gf_object object, uint32_t* changed) const noexcept {
        if (table_.struct_size < 48u || table_.undo == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.undo(object, changed);
        return called;
    }

    [[nodiscard]] gf_status redo(gf_object object, uint32_t* changed) const noexcept {
        if (table_.struct_size < 56u || table_.redo == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.redo(object, changed);
        return called;
    }

    [[nodiscard]] gf_status clear_undo_history(gf_object object) const noexcept {
        if (table_.struct_size < 64u || table_.clear_undo_history == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.clear_undo_history(object);
        return called;
    }

    [[nodiscard]] gf_status set_decorations(gf_object object, uint32_t layer, const gf_text_decoration* decorations,
                                            uint64_t count) const noexcept {
        if (table_.struct_size < 72u || table_.set_decorations == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_decorations(object, layer, decorations, count);
        return called;
    }

    [[nodiscard]] gf_status replace_decorations(gf_object object, uint32_t layer, uint64_t start, uint64_t end,
                                                const gf_text_decoration* decorations, uint64_t count) const noexcept {
        if (table_.struct_size < 80u || table_.replace_decorations == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.replace_decorations(object, layer, start, end, decorations, count);
        return called;
    }

    [[nodiscard]] gf_status clear_decorations(gf_object object) const noexcept {
        if (table_.struct_size < 88u || table_.clear_decorations == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.clear_decorations(object);
        return called;
    }

    [[nodiscard]] gf_status decoration_count(gf_object object, uint32_t layer, uint64_t* count) const noexcept {
        if (table_.struct_size < 96u || table_.decoration_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.decoration_count(object, layer, count);
        return called;
    }

    [[nodiscard]] gf_status decoration_at(gf_object object, uint32_t layer, uint64_t index,
                                          gf_text_decoration* decoration) const noexcept {
        if (table_.struct_size < 104u || table_.decoration_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.decoration_at(object, layer, index, decoration);
        return called;
    }

    [[nodiscard]] gf_status utf8_to_utf16_offset(gf_object object, uint64_t utf8_offset,
                                                 uint64_t* utf16_offset) const noexcept {
        if (table_.struct_size < 112u || table_.utf8_to_utf16_offset == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.utf8_to_utf16_offset(object, utf8_offset, utf16_offset);
        return called;
    }

    [[nodiscard]] gf_status utf16_to_utf8_offset(gf_object object, uint64_t utf16_offset,
                                                 uint64_t* utf8_offset) const noexcept {
        if (table_.struct_size < 120u || table_.utf16_to_utf8_offset == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.utf16_to_utf8_offset(object, utf16_offset, utf8_offset);
        return called;
    }

private:
    gf_text_editing_table table_;
};

// gf_overlays_table, negotiated as GF_TABLE_OVERLAYS.
class OverlaysTable {
public:
    OverlaysTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(OverlaysTable& output) noexcept {
        gf_overlays_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_OVERLAYS, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = OverlaysTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static OverlaysTable adopt(const gf_overlays_table& adopted_table) noexcept {
        OverlaysTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_overlays_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status open_overlay(gf_object owner, gf_object overlay) const noexcept {
        if (table_.struct_size < 16u || table_.open_overlay == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.open_overlay(owner, overlay);
        return called;
    }

    [[nodiscard]] gf_status close_overlay(gf_object overlay) const noexcept {
        if (table_.struct_size < 24u || table_.close_overlay == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.close_overlay(overlay);
        return called;
    }

    [[nodiscard]] gf_status set_tool_tip(gf_object tool_tip, gf_object target, gf_utf8_view text) const noexcept {
        if (table_.struct_size < 32u || table_.set_tool_tip == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_tool_tip(tool_tip, target, text);
        return called;
    }

    [[nodiscard]] gf_status show_tool_tip(gf_object tool_tip, gf_object target, uint64_t duration_ms) const noexcept {
        if (table_.struct_size < 40u || table_.show_tool_tip == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.show_tool_tip(tool_tip, target, duration_ms);
        return called;
    }

    [[nodiscard]] gf_status hide_tool_tip(gf_object tool_tip) const noexcept {
        if (table_.struct_size < 48u || table_.hide_tool_tip == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.hide_tool_tip(tool_tip);
        return called;
    }

    [[nodiscard]] gf_status open_anchored(gf_object anchor, gf_object content,
                                          const gf_anchored_overlay_options* options) const noexcept {
        if (table_.struct_size < 56u || table_.open_anchored == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.open_anchored(anchor, content, options);
        return called;
    }

    [[nodiscard]] gf_status close_anchored(gf_object content) const noexcept {
        if (table_.struct_size < 64u || table_.close_anchored == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.close_anchored(content);
        return called;
    }

    [[nodiscard]] gf_status set_tool_tips_shown(gf_object window, gf_tool_tips_setting setting) const noexcept {
        if (table_.struct_size < 72u || table_.set_tool_tips_shown == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_tool_tips_shown(window, setting);
        return called;
    }

    [[nodiscard]] gf_status tool_tips_shown(gf_object window, uint32_t* shown,
                                            gf_tool_tips_setting* setting) const noexcept {
        if (table_.struct_size < 80u || table_.tool_tips_shown == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.tool_tips_shown(window, shown, setting);
        return called;
    }

private:
    gf_overlays_table table_;
};

// gf_property_grid_table, negotiated as GF_TABLE_PROPERTY_GRID.
class PropertyGridTable {
public:
    PropertyGridTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(PropertyGridTable& output) noexcept {
        gf_property_grid_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_PROPERTY_GRID, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = PropertyGridTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static PropertyGridTable adopt(const gf_property_grid_table& adopted_table) noexcept {
        PropertyGridTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_property_grid_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status select_objects(gf_object grid, const gf_object* objects, uint64_t count) const noexcept {
        if (table_.struct_size < 16u || table_.select_objects == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.select_objects(grid, objects, count);
        return called;
    }

    [[nodiscard]] gf_status refresh(gf_object grid) const noexcept {
        if (table_.struct_size < 24u || table_.refresh == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.refresh(grid);
        return called;
    }

    [[nodiscard]] gf_status try_set_text(gf_object grid, gf_utf8_view name, gf_utf8_view text,
                                         uint32_t* accepted) const noexcept {
        if (table_.struct_size < 32u || table_.try_set_text == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.try_set_text(grid, name, text, accepted);
        return called;
    }

    [[nodiscard]] gf_status reset_property(gf_object grid, gf_utf8_view name, uint32_t* reset) const noexcept {
        if (table_.struct_size < 40u || table_.reset_property == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.reset_property(grid, name, reset);
        return called;
    }

    [[nodiscard]] gf_status activate_editor(gf_object grid, gf_utf8_view name, uint32_t* activated) const noexcept {
        if (table_.struct_size < 48u || table_.activate_editor == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.activate_editor(grid, name, activated);
        return called;
    }

private:
    gf_property_grid_table table_;
};

// gf_custom_controls_table, negotiated as GF_TABLE_CUSTOM_CONTROLS.
class CustomControlsTable {
public:
    CustomControlsTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(CustomControlsTable& output) noexcept {
        gf_custom_controls_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_CUSTOM_CONTROLS, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = CustomControlsTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static CustomControlsTable adopt(const gf_custom_controls_table& adopted_table) noexcept {
        CustomControlsTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_custom_controls_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status create(const gf_custom_control_spec* spec, gf_utf8_view stable_id,
                                   gf_object* object) const noexcept {
        if (table_.struct_size < 16u || table_.create == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.create(spec, stable_id, object);
        return called;
    }

    [[nodiscard]] gf_status notify_changed(gf_object object, uint64_t index) const noexcept {
        if (table_.struct_size < 24u || table_.notify_changed == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.notify_changed(object, index);
        return called;
    }

    [[nodiscard]] gf_status load_composite(const gf_composite_spec* spec, gf_object* definition) const noexcept {
        if (table_.struct_size < 32u || table_.load_composite == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.load_composite(spec, definition);
        return called;
    }

    [[nodiscard]] gf_status create_composite(gf_object definition, gf_utf8_view stable_id,
                                             gf_object* object) const noexcept {
        if (table_.struct_size < 40u || table_.create_composite == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.create_composite(definition, stable_id, object);
        return called;
    }

    [[nodiscard]] gf_status perform_composite(gf_object control, gf_utf8_view command,
                                              uint32_t* performed) const noexcept {
        if (table_.struct_size < 48u || table_.perform_composite == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.perform_composite(control, command, performed);
        return called;
    }

    [[nodiscard]] gf_status composite_child(gf_object control, gf_utf8_view local_id, gf_object* child) const noexcept {
        if (table_.struct_size < 56u || table_.composite_child == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.composite_child(control, local_id, child);
        return called;
    }

    [[nodiscard]] gf_status open_publication(gf_object control, const gf_publication_spec* spec) const noexcept {
        if (table_.struct_size < 64u || table_.open_publication == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.open_publication(control, spec);
        return called;
    }

    [[nodiscard]] gf_status need_publication(gf_object control) const noexcept {
        if (table_.struct_size < 72u || table_.need_publication == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.need_publication(control);
        return called;
    }

    [[nodiscard]] gf_status withdraw_publication(gf_object control) const noexcept {
        if (table_.struct_size < 80u || table_.withdraw_publication == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.withdraw_publication(control);
        return called;
    }

    [[nodiscard]] gf_status decline_publication(gf_object control, uint64_t ticket) const noexcept {
        if (table_.struct_size < 88u || table_.decline_publication == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.decline_publication(control, ticket);
        return called;
    }

    [[nodiscard]] gf_status close_publication(gf_object control) const noexcept {
        if (table_.struct_size < 96u || table_.close_publication == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.close_publication(control);
        return called;
    }

private:
    gf_custom_controls_table table_;
};

// gf_bindings_table, negotiated as GF_TABLE_BINDINGS.
class BindingsTable {
public:
    BindingsTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(BindingsTable& output) noexcept {
        gf_bindings_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_BINDINGS, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = BindingsTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static BindingsTable adopt(const gf_bindings_table& adopted_table) noexcept {
        BindingsTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_bindings_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status bind(const gf_binding_arguments* arguments, gf_object* binding) const noexcept {
        if (table_.struct_size < 16u || table_.bind == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.bind(arguments, binding);
        return called;
    }

    [[nodiscard]] gf_status unbind(gf_object binding) const noexcept {
        if (table_.struct_size < 24u || table_.unbind == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.unbind(binding);
        return called;
    }

    [[nodiscard]] gf_status read_value(gf_object binding, uint32_t* updated) const noexcept {
        if (table_.struct_size < 32u || table_.read_value == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.read_value(binding, updated);
        return called;
    }

    [[nodiscard]] gf_status write_value(gf_object binding, uint32_t* updated) const noexcept {
        if (table_.struct_size < 40u || table_.write_value == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.write_value(binding, updated);
        return called;
    }

    [[nodiscard]] gf_status add_record(gf_object source, const gf_binding_record* record,
                                       uint64_t* index) const noexcept {
        if (table_.struct_size < 48u || table_.add_record == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.add_record(source, record, index);
        return called;
    }

    [[nodiscard]] gf_status insert_record(gf_object source, uint64_t index,
                                          const gf_binding_record* record) const noexcept {
        if (table_.struct_size < 56u || table_.insert_record == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.insert_record(source, index, record);
        return called;
    }

    [[nodiscard]] gf_status remove_record(gf_object source, uint64_t index, uint32_t* removed) const noexcept {
        if (table_.struct_size < 64u || table_.remove_record == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.remove_record(source, index, removed);
        return called;
    }

    [[nodiscard]] gf_status clear_records(gf_object source) const noexcept {
        if (table_.struct_size < 72u || table_.clear_records == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.clear_records(source);
        return called;
    }

    [[nodiscard]] gf_status set_position(gf_object source, int64_t position, uint32_t* moved) const noexcept {
        if (table_.struct_size < 80u || table_.set_position == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_position(source, position, moved);
        return called;
    }

    [[nodiscard]] gf_status position(gf_object source, int64_t* position, uint64_t* count) const noexcept {
        if (table_.struct_size < 88u || table_.position == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.position(source, position, count);
        return called;
    }

    [[nodiscard]] gf_status current_field(gf_object source, gf_utf8_view field, gf_value* value, char* text_buffer,
                                          uint64_t text_capacity, uint64_t* text_required) const noexcept {
        if (table_.struct_size < 96u || table_.current_field == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.current_field(source, field, value, text_buffer, text_capacity, text_required);
        return called;
    }

    [[nodiscard]] gf_status set_current_field(gf_object source, gf_utf8_view field, const gf_value* value,
                                              uint32_t* accepted) const noexcept {
        if (table_.struct_size < 104u || table_.set_current_field == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_current_field(source, field, value, accepted);
        return called;
    }

    [[nodiscard]] gf_status add_records(gf_object source, const gf_binding_record* records, uint64_t count,
                                        uint64_t* first) const noexcept {
        if (table_.struct_size < 112u || table_.add_records == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.add_records(source, records, count, first);
        return called;
    }

    [[nodiscard]] gf_status set_provider(gf_object source, const gf_binding_column* columns, uint64_t column_count,
                                         const gf_binding_provider_callbacks* callbacks,
                                         uint64_t* provider) const noexcept {
        if (table_.struct_size < 120u || table_.set_provider == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_provider(source, columns, column_count, callbacks, provider);
        return called;
    }

    [[nodiscard]] gf_status notify(uint64_t provider, gf_binding_notification_kind kind, uint64_t row, uint64_t count,
                                   uint64_t target) const noexcept {
        if (table_.struct_size < 128u || table_.notify == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.notify(provider, kind, row, count, target);
        return called;
    }

    [[nodiscard]] gf_status set_sort(gf_object source, const gf_binding_sort_key* keys, uint64_t count) const noexcept {
        if (table_.struct_size < 136u || table_.set_sort == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_sort(source, keys, count);
        return called;
    }

    [[nodiscard]] gf_status set_filter(gf_object source, const gf_binding_predicate* predicates,
                                       uint64_t count) const noexcept {
        if (table_.struct_size < 144u || table_.set_filter == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_filter(source, predicates, count);
        return called;
    }

    [[nodiscard]] gf_status generation(gf_object source, uint64_t* generation, uint64_t* count) const noexcept {
        if (table_.struct_size < 152u || table_.generation == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.generation(source, generation, count);
        return called;
    }

    [[nodiscard]] gf_status read_cell(gf_object source, uint64_t generation, uint64_t row, uint64_t column,
                                      gf_value* value, char* text_buffer, uint64_t text_capacity,
                                      uint64_t* text_required) const noexcept {
        if (table_.struct_size < 160u || table_.read_cell == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.read_cell(source, generation, row, column, value, text_buffer, text_capacity,
                                                  text_required);
        return called;
    }

private:
    gf_bindings_table table_;
};

// gf_subsurfaces_table, negotiated as GF_TABLE_SUBSURFACES.
class SubsurfacesTable {
public:
    SubsurfacesTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(SubsurfacesTable& output) noexcept {
        gf_subsurfaces_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_SUBSURFACES, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = SubsurfacesTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static SubsurfacesTable adopt(const gf_subsurfaces_table& adopted_table) noexcept {
        SubsurfacesTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_subsurfaces_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status set_content(gf_object host, const gf_subsurface_content* content) const noexcept {
        if (table_.struct_size < 16u || table_.set_content == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_content(host, content);
        return called;
    }

    [[nodiscard]] gf_status set_root(gf_object root) const noexcept {
        if (table_.struct_size < 24u || table_.set_root == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_root(root);
        return called;
    }

    [[nodiscard]] gf_status state(gf_object host, gf_subsurface_state* state) const noexcept {
        if (table_.struct_size < 32u || table_.state == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.state(host, state);
        return called;
    }

    [[nodiscard]] gf_status content_epoch(gf_object host, uint64_t* epoch) const noexcept {
        if (table_.struct_size < 40u || table_.content_epoch == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.content_epoch(host, epoch);
        return called;
    }

    [[nodiscard]] gf_status failure(gf_object host, char* buffer, uint64_t capacity,
                                    uint64_t* required) const noexcept {
        if (table_.struct_size < 48u || table_.failure == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.failure(host, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status set_termination_grace(gf_object host, uint64_t milliseconds) const noexcept {
        if (table_.struct_size < 56u || table_.set_termination_grace == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_termination_grace(host, milliseconds);
        return called;
    }

    [[nodiscard]] gf_status managed_diagnostics(gf_object host, gf_managed_diagnostics* diagnostics) const noexcept {
        if (table_.struct_size < 64u || table_.managed_diagnostics == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.managed_diagnostics(host, diagnostics);
        return called;
    }

private:
    gf_subsurfaces_table table_;
};

// gf_application_table, negotiated as GF_TABLE_APPLICATION.
class ApplicationTable {
public:
    ApplicationTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(ApplicationTable& output) noexcept {
        gf_application_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_APPLICATION, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = ApplicationTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static ApplicationTable adopt(const gf_application_table& adopted_table) noexcept {
        ApplicationTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_application_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status create(const gf_application_config* config, gf_theme_report* report) const noexcept {
        if (table_.struct_size < 16u || table_.create == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.create(config, report);
        return called;
    }

    [[nodiscard]] gf_status close(uint64_t* windows_alive) const noexcept {
        if (table_.struct_size < 24u || table_.close == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.close(windows_alive);
        return called;
    }

    [[nodiscard]] gf_status state(gf_application_state* state) const noexcept {
        if (table_.struct_size < 32u || table_.state == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.state(state);
        return called;
    }

    [[nodiscard]] gf_status set_program_identity(const gf_program_identity* identity) const noexcept {
        if (table_.struct_size < 40u || table_.set_program_identity == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_program_identity(identity);
        return called;
    }

private:
    gf_application_table table_;
};

// gf_rules_table, negotiated as GF_TABLE_RULES.
class RulesTable {
public:
    RulesTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(RulesTable& output) noexcept {
        gf_rules_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_RULES, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = RulesTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static RulesTable adopt(const gf_rules_table& adopted_table) noexcept {
        RulesTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_rules_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status add(gf_object window, const gf_rule* rule, gf_rule_token* token) const noexcept {
        if (table_.struct_size < 16u || table_.add == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.add(window, rule, token);
        return called;
    }

    [[nodiscard]] gf_status remove(gf_rule_token token) const noexcept {
        if (table_.struct_size < 24u || table_.remove == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.remove(token);
        return called;
    }

    [[nodiscard]] gf_status state(gf_rule_token token, gf_rule_state* state) const noexcept {
        if (table_.struct_size < 32u || table_.state == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.state(token, state);
        return called;
    }

private:
    gf_rules_table table_;
};

// gf_data_grid_table, negotiated as GF_TABLE_DATA_GRID.
class DataGridTable {
public:
    DataGridTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(DataGridTable& output) noexcept {
        gf_data_grid_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_DATA_GRID, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = DataGridTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static DataGridTable adopt(const gf_data_grid_table& adopted_table) noexcept {
        DataGridTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_data_grid_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status column_count(gf_object grid, uint64_t* count) const noexcept {
        if (table_.struct_size < 16u || table_.column_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.column_count(grid, count);
        return called;
    }

    [[nodiscard]] gf_status column_at(gf_object grid, uint64_t index, gf_data_grid_column* column, char* text_buffer,
                                      uint64_t text_capacity, uint64_t* text_required) const noexcept {
        if (table_.struct_size < 24u || table_.column_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.column_at(grid, index, column, text_buffer, text_capacity, text_required);
        return called;
    }

    [[nodiscard]] gf_status column_item(gf_object grid, uint64_t column, uint64_t item, char* buffer, uint64_t capacity,
                                        uint64_t* required) const noexcept {
        if (table_.struct_size < 32u || table_.column_item == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.column_item(grid, column, item, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status insert_column(gf_object grid, uint64_t index,
                                          const gf_data_grid_column* column) const noexcept {
        if (table_.struct_size < 40u || table_.insert_column == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.insert_column(grid, index, column);
        return called;
    }

    [[nodiscard]] gf_status remove_column(gf_object grid, uint64_t index) const noexcept {
        if (table_.struct_size < 48u || table_.remove_column == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.remove_column(grid, index);
        return called;
    }

    [[nodiscard]] gf_status column_index(gf_object grid, gf_utf8_view name, uint64_t* index) const noexcept {
        if (table_.struct_size < 56u || table_.column_index == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.column_index(grid, name, index);
        return called;
    }

    [[nodiscard]] gf_status set_column_header_text(gf_object grid, uint64_t column, gf_utf8_view text) const noexcept {
        if (table_.struct_size < 64u || table_.set_column_header_text == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_column_header_text(grid, column, text);
        return called;
    }

    [[nodiscard]] gf_status set_column_width(gf_object grid, uint64_t column, double width) const noexcept {
        if (table_.struct_size < 72u || table_.set_column_width == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_column_width(grid, column, width);
        return called;
    }

    [[nodiscard]] gf_status set_column_read_only(gf_object grid, uint64_t column, uint32_t read_only) const noexcept {
        if (table_.struct_size < 80u || table_.set_column_read_only == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_column_read_only(grid, column, read_only);
        return called;
    }

    [[nodiscard]] gf_status set_column_hidden(gf_object grid, uint64_t column, uint32_t hidden) const noexcept {
        if (table_.struct_size < 88u || table_.set_column_hidden == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_column_hidden(grid, column, hidden);
        return called;
    }

    [[nodiscard]] gf_status row_count(gf_object grid, uint64_t* count, int64_t* new_row) const noexcept {
        if (table_.struct_size < 96u || table_.row_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.row_count(grid, count, new_row);
        return called;
    }

    [[nodiscard]] gf_status insert_rows(gf_object grid, uint64_t index, const gf_data_grid_row* rows,
                                        uint64_t count) const noexcept {
        if (table_.struct_size < 104u || table_.insert_rows == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.insert_rows(grid, index, rows, count);
        return called;
    }

    [[nodiscard]] gf_status append_rows(gf_object grid, const gf_data_grid_row* rows, uint64_t count,
                                        uint64_t* first) const noexcept {
        if (table_.struct_size < 112u || table_.append_rows == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.append_rows(grid, rows, count, first);
        return called;
    }

    [[nodiscard]] gf_status erase_rows(gf_object grid, uint64_t index, uint64_t count) const noexcept {
        if (table_.struct_size < 120u || table_.erase_rows == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.erase_rows(grid, index, count);
        return called;
    }

    [[nodiscard]] gf_status replace_row(gf_object grid, uint64_t index, const gf_data_grid_row* row) const noexcept {
        if (table_.struct_size < 128u || table_.replace_row == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.replace_row(grid, index, row);
        return called;
    }

    [[nodiscard]] gf_status clear_rows(gf_object grid) const noexcept {
        if (table_.struct_size < 136u || table_.clear_rows == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.clear_rows(grid);
        return called;
    }

    [[nodiscard]] gf_status row_id(gf_object grid, uint64_t position, char* buffer, uint64_t capacity,
                                   uint64_t* required) const noexcept {
        if (table_.struct_size < 144u || table_.row_id == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.row_id(grid, position, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status row_position(gf_object grid, gf_utf8_view row_id, uint64_t* position) const noexcept {
        if (table_.struct_size < 152u || table_.row_position == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.row_position(grid, row_id, position);
        return called;
    }

    [[nodiscard]] gf_status cell_value(gf_object grid, gf_utf8_view row_id, uint64_t column, gf_value_kind as_kind,
                                       gf_value* value, char* text_buffer, uint64_t text_capacity,
                                       uint64_t* text_required) const noexcept {
        if (table_.struct_size < 160u || table_.cell_value == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.cell_value(grid, row_id, column, as_kind, value, text_buffer, text_capacity,
                                                   text_required);
        return called;
    }

    [[nodiscard]] gf_status set_cell_value(gf_object grid, gf_utf8_view row_id, uint64_t column, const gf_value* value,
                                           uint32_t* accepted) const noexcept {
        if (table_.struct_size < 168u || table_.set_cell_value == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_cell_value(grid, row_id, column, value, accepted);
        return called;
    }

    [[nodiscard]] gf_status cell_text(gf_object grid, gf_utf8_view row_id, uint64_t column, char* buffer,
                                      uint64_t capacity, uint64_t* required) const noexcept {
        if (table_.struct_size < 176u || table_.cell_text == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.cell_text(grid, row_id, column, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status read_cells(gf_object grid, uint64_t column, uint64_t first_row, uint64_t row_count,
                                       gf_value* values, char* text_buffer, uint64_t text_capacity,
                                       uint64_t* text_required) const noexcept {
        if (table_.struct_size < 184u || table_.read_cells == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.read_cells(grid, column, first_row, row_count, values, text_buffer,
                                                   text_capacity, text_required);
        return called;
    }

    [[nodiscard]] gf_status current_cell(gf_object grid, uint32_t* present, uint64_t* row,
                                         uint64_t* column) const noexcept {
        if (table_.struct_size < 192u || table_.current_cell == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.current_cell(grid, present, row, column);
        return called;
    }

    [[nodiscard]] gf_status set_current_cell(gf_object grid, gf_utf8_view row_id, uint64_t column,
                                             uint32_t* moved) const noexcept {
        if (table_.struct_size < 200u || table_.set_current_cell == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_current_cell(grid, row_id, column, moved);
        return called;
    }

    [[nodiscard]] gf_status selected_rows(gf_object grid, uint64_t* positions, uint64_t capacity,
                                          uint64_t* count) const noexcept {
        if (table_.struct_size < 208u || table_.selected_rows == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.selected_rows(grid, positions, capacity, count);
        return called;
    }

    [[nodiscard]] gf_status selected_cells(gf_object grid, gf_data_grid_cell* cells, uint64_t capacity,
                                           uint64_t* count) const noexcept {
        if (table_.struct_size < 216u || table_.selected_cells == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.selected_cells(grid, cells, capacity, count);
        return called;
    }

    [[nodiscard]] gf_status set_row_selected(gf_object grid, gf_utf8_view row_id, uint32_t selected) const noexcept {
        if (table_.struct_size < 224u || table_.set_row_selected == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_row_selected(grid, row_id, selected);
        return called;
    }

    [[nodiscard]] gf_status set_cell_selected(gf_object grid, gf_utf8_view row_id, uint64_t column,
                                              uint32_t selected) const noexcept {
        if (table_.struct_size < 232u || table_.set_cell_selected == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_cell_selected(grid, row_id, column, selected);
        return called;
    }

    [[nodiscard]] gf_status clear_selection(gf_object grid) const noexcept {
        if (table_.struct_size < 240u || table_.clear_selection == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.clear_selection(grid);
        return called;
    }

    [[nodiscard]] gf_status select_all(gf_object grid) const noexcept {
        if (table_.struct_size < 248u || table_.select_all == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.select_all(grid);
        return called;
    }

    [[nodiscard]] gf_status begin_edit(gf_object grid, uint32_t select_all, uint32_t* began) const noexcept {
        if (table_.struct_size < 256u || table_.begin_edit == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.begin_edit(grid, select_all, began);
        return called;
    }

    [[nodiscard]] gf_status end_edit(gf_object grid, uint32_t* committed) const noexcept {
        if (table_.struct_size < 264u || table_.end_edit == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.end_edit(grid, committed);
        return called;
    }

    [[nodiscard]] gf_status cancel_edit(gf_object grid) const noexcept {
        if (table_.struct_size < 272u || table_.cancel_edit == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.cancel_edit(grid);
        return called;
    }

private:
    gf_data_grid_table table_;
};

// gf_docking_table, negotiated as GF_TABLE_DOCKING.
class DockingTable {
public:
    DockingTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(DockingTable& output) noexcept {
        gf_docking_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_DOCKING, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = DockingTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static DockingTable adopt(const gf_docking_table& adopted_table) noexcept {
        DockingTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_docking_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status register_panel(gf_object workspace, const gf_dock_panel* panel) const noexcept {
        if (table_.struct_size < 16u || table_.register_panel == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.register_panel(workspace, panel);
        return called;
    }

    [[nodiscard]] gf_status set_panel_content(gf_object workspace, gf_utf8_view panel,
                                              gf_object content) const noexcept {
        if (table_.struct_size < 24u || table_.set_panel_content == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_panel_content(workspace, panel, content);
        return called;
    }

    [[nodiscard]] gf_status set_panel_title(gf_object workspace, gf_utf8_view panel,
                                            gf_utf8_view title) const noexcept {
        if (table_.struct_size < 32u || table_.set_panel_title == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_panel_title(workspace, panel, title);
        return called;
    }

    [[nodiscard]] gf_status apply_edit(gf_object workspace, const gf_dock_edit* edit,
                                       gf_dock_refusal* refusal) const noexcept {
        if (table_.struct_size < 40u || table_.apply_edit == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.apply_edit(workspace, edit, refusal);
        return called;
    }

    [[nodiscard]] gf_status locate(gf_object workspace, gf_utf8_view panel, gf_dock_location* location) const noexcept {
        if (table_.struct_size < 48u || table_.locate == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.locate(workspace, panel, location);
        return called;
    }

    [[nodiscard]] gf_status save_layout(gf_object workspace, char* buffer, uint64_t capacity,
                                        uint64_t* required) const noexcept {
        if (table_.struct_size < 56u || table_.save_layout == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.save_layout(workspace, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status load_layout(gf_object workspace, gf_utf8_view xml,
                                        uint64_t* diagnostic_count) const noexcept {
        if (table_.struct_size < 64u || table_.load_layout == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.load_layout(workspace, xml, diagnostic_count);
        return called;
    }

    [[nodiscard]] gf_status activate_panel(gf_object workspace, gf_utf8_view panel) const noexcept {
        if (table_.struct_size < 72u || table_.activate_panel == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.activate_panel(workspace, panel);
        return called;
    }

    [[nodiscard]] gf_status attach_windows(gf_object workspace) const noexcept {
        if (table_.struct_size < 80u || table_.attach_windows == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.attach_windows(workspace);
        return called;
    }

    [[nodiscard]] gf_status document_area(gf_object workspace, uint32_t* node) const noexcept {
        if (table_.struct_size < 88u || table_.document_area == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.document_area(workspace, node);
        return called;
    }

    [[nodiscard]] gf_status panel_at(gf_object workspace, uint32_t stack, uint64_t index, char* buffer,
                                     uint64_t capacity, uint64_t* required) const noexcept {
        if (table_.struct_size < 96u || table_.panel_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.panel_at(workspace, stack, index, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status floating_sites(gf_object workspace, uint32_t* sites, uint64_t capacity,
                                           uint64_t* count) const noexcept {
        if (table_.struct_size < 104u || table_.floating_sites == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.floating_sites(workspace, sites, capacity, count);
        return called;
    }

    [[nodiscard]] gf_status floating_site(gf_object workspace, uint32_t site, gf_logical_rect* frame,
                                          uint32_t* first_stack) const noexcept {
        if (table_.struct_size < 112u || table_.floating_site == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.floating_site(workspace, site, frame, first_stack);
        return called;
    }

    [[nodiscard]] gf_status update_panel(gf_object workspace, const gf_dock_panel* panel) const noexcept {
        if (table_.struct_size < 120u || table_.update_panel == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.update_panel(workspace, panel);
        return called;
    }

    [[nodiscard]] gf_status set_options(gf_object workspace, const gf_dock_options* options) const noexcept {
        if (table_.struct_size < 128u || table_.set_options == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_options(workspace, options);
        return called;
    }

    [[nodiscard]] gf_status set_floating_window_visibility(gf_object workspace, uint32_t site,
                                                           gf_dock_window_visibility visibility) const noexcept {
        if (table_.struct_size < 136u || table_.set_floating_window_visibility == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_floating_window_visibility(workspace, site, visibility);
        return called;
    }

    [[nodiscard]] gf_status document_presentation(gf_object workspace,
                                                  gf_dock_document_presentation* presentation) const noexcept {
        if (table_.struct_size < 144u || table_.document_presentation == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.document_presentation(workspace, presentation);
        return called;
    }

    [[nodiscard]] gf_status arrange_frames(gf_object workspace, gf_dock_frame_arrangement arrangement,
                                           gf_dock_refusal* refusal) const noexcept {
        if (table_.struct_size < 152u || table_.arrange_frames == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.arrange_frames(workspace, arrangement, refusal);
        return called;
    }

    [[nodiscard]] gf_status frame_memory(gf_object workspace, gf_utf8_view document,
                                         gf_dock_frame_memory* frame) const noexcept {
        if (table_.struct_size < 160u || table_.frame_memory == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.frame_memory(workspace, document, frame);
        return called;
    }

    [[nodiscard]] gf_status set_frame_icons_at_bottom(gf_object workspace, uint32_t bottom) const noexcept {
        if (table_.struct_size < 168u || table_.set_frame_icons_at_bottom == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_frame_icons_at_bottom(workspace, bottom);
        return called;
    }

    [[nodiscard]] gf_status area_document_count(gf_object workspace, uint64_t* count) const noexcept {
        if (table_.struct_size < 176u || table_.area_document_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.area_document_count(workspace, count);
        return called;
    }

    [[nodiscard]] gf_status area_document_at(gf_object workspace, uint64_t index, char* buffer, uint64_t capacity,
                                             uint64_t* required) const noexcept {
        if (table_.struct_size < 184u || table_.area_document_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.area_document_at(workspace, index, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status area_active_document(gf_object workspace, char* buffer, uint64_t capacity,
                                                 uint64_t* required) const noexcept {
        if (table_.struct_size < 192u || table_.area_active_document == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.area_active_document(workspace, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status set_panel_menu_strip(gf_object workspace, gf_utf8_view panel,
                                                 gf_object strip) const noexcept {
        if (table_.struct_size < 200u || table_.set_panel_menu_strip == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_panel_menu_strip(workspace, panel, strip);
        return called;
    }

    [[nodiscard]] gf_status merged_document(gf_object workspace, char* buffer, uint64_t capacity,
                                            uint64_t* required) const noexcept {
        if (table_.struct_size < 208u || table_.merged_document == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.merged_document(workspace, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status set_merge_tool_strip(gf_object workspace, gf_object strip) const noexcept {
        if (table_.struct_size < 216u || table_.set_merge_tool_strip == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_merge_tool_strip(workspace, strip);
        return called;
    }

    [[nodiscard]] gf_status merge_tool_strip(gf_object workspace, gf_object* strip) const noexcept {
        if (table_.struct_size < 224u || table_.merge_tool_strip == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.merge_tool_strip(workspace, strip);
        return called;
    }

    [[nodiscard]] gf_status set_panel_tool_strip(gf_object workspace, gf_utf8_view panel,
                                                 gf_object strip) const noexcept {
        if (table_.struct_size < 232u || table_.set_panel_tool_strip == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_panel_tool_strip(workspace, panel, strip);
        return called;
    }

    [[nodiscard]] gf_status merged_tool_strip_document(gf_object workspace, char* buffer, uint64_t capacity,
                                                       uint64_t* required) const noexcept {
        if (table_.struct_size < 240u || table_.merged_tool_strip_document == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.merged_tool_strip_document(workspace, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status set_merge_ribbon(gf_object workspace, gf_object ribbon) const noexcept {
        if (table_.struct_size < 248u || table_.set_merge_ribbon == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_merge_ribbon(workspace, ribbon);
        return called;
    }

    [[nodiscard]] gf_status merge_ribbon(gf_object workspace, gf_object* ribbon) const noexcept {
        if (table_.struct_size < 256u || table_.merge_ribbon == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.merge_ribbon(workspace, ribbon);
        return called;
    }

    [[nodiscard]] gf_status set_panel_ribbon(gf_object workspace, gf_utf8_view panel, gf_object ribbon) const noexcept {
        if (table_.struct_size < 264u || table_.set_panel_ribbon == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_panel_ribbon(workspace, panel, ribbon);
        return called;
    }

    [[nodiscard]] gf_status merged_ribbon_document(gf_object workspace, char* buffer, uint64_t capacity,
                                                   uint64_t* required) const noexcept {
        if (table_.struct_size < 272u || table_.merged_ribbon_document == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.merged_ribbon_document(workspace, buffer, capacity, required);
        return called;
    }

private:
    gf_docking_table table_;
};

// gf_fonts_table, negotiated as GF_TABLE_FONTS.
class FontsTable {
public:
    FontsTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(FontsTable& output) noexcept {
        gf_fonts_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_FONTS, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = FontsTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static FontsTable adopt(const gf_fonts_table& adopted_table) noexcept {
        FontsTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_fonts_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status family_id(gf_utf8_view name, uint32_t* family) const noexcept {
        if (table_.struct_size < 16u || table_.family_id == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.family_id(name, family);
        return called;
    }

    [[nodiscard]] gf_status family_name(uint32_t family, char* buffer, uint64_t capacity,
                                        uint64_t* required) const noexcept {
        if (table_.struct_size < 24u || table_.family_name == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.family_name(family, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status load_family(gf_utf8_view name, const gf_app_font_face* faces, uint64_t face_count,
                                        uint32_t* family) const noexcept {
        if (table_.struct_size < 32u || table_.load_family == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.load_family(name, faces, face_count, family);
        return called;
    }

    [[nodiscard]] gf_status unload_family(uint32_t family, uint32_t* deferred) const noexcept {
        if (table_.struct_size < 40u || table_.unload_family == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.unload_family(family, deferred);
        return called;
    }

private:
    gf_fonts_table table_;
};

// gf_help_table, negotiated as GF_TABLE_HELP.
class HelpTable {
public:
    HelpTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(HelpTable& output) noexcept {
        gf_help_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_HELP, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = HelpTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static HelpTable adopt(const gf_help_table& adopted_table) noexcept {
        HelpTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_help_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status attach(gf_object system, gf_object window) const noexcept {
        if (table_.struct_size < 16u || table_.attach == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.attach(system, window);
        return called;
    }

    [[nodiscard]] gf_status detach(gf_object system, gf_object window) const noexcept {
        if (table_.struct_size < 24u || table_.detach == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.detach(system, window);
        return called;
    }

    [[nodiscard]] gf_status load_built_in(gf_object system, gf_utf8_view locale_xml) const noexcept {
        if (table_.struct_size < 32u || table_.load_built_in == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.load_built_in(system, locale_xml);
        return called;
    }

    [[nodiscard]] gf_status show(gf_object system, gf_utf8_view stable_id, uint32_t* shown) const noexcept {
        if (table_.struct_size < 40u || table_.show == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.show(system, stable_id, shown);
        return called;
    }

    [[nodiscard]] gf_status show_navigator(gf_object system, gf_help_navigator navigator, gf_utf8_view text,
                                           uint32_t* shown) const noexcept {
        if (table_.struct_size < 48u || table_.show_navigator == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.show_navigator(system, navigator, text, shown);
        return called;
    }

    [[nodiscard]] gf_status show_popup(gf_object system, gf_utf8_view stable_id, gf_object anchor,
                                       uint32_t* shown) const noexcept {
        if (table_.struct_size < 56u || table_.show_popup == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.show_popup(system, stable_id, anchor, shown);
        return called;
    }

    [[nodiscard]] gf_status resolve(gf_object system, gf_object control, char* buffer, uint64_t capacity,
                                    uint64_t* required, uint32_t* home) const noexcept {
        if (table_.struct_size < 64u || table_.resolve == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.resolve(system, control, buffer, capacity, required, home);
        return called;
    }

    [[nodiscard]] gf_status enter_help_mode(gf_object system, gf_object window, uint32_t* entered) const noexcept {
        if (table_.struct_size < 72u || table_.enter_help_mode == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.enter_help_mode(system, window, entered);
        return called;
    }

    [[nodiscard]] gf_status cancel_help_mode(gf_object system) const noexcept {
        if (table_.struct_size < 80u || table_.cancel_help_mode == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.cancel_help_mode(system);
        return called;
    }

    [[nodiscard]] gf_status load_translation(gf_object system, gf_utf8_view locale_xml) const noexcept {
        if (table_.struct_size < 88u || table_.load_translation == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.load_translation(system, locale_xml);
        return called;
    }

    [[nodiscard]] gf_status load_user_overrides(gf_object system, gf_utf8_view locale_xml) const noexcept {
        if (table_.struct_size < 96u || table_.load_user_overrides == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.load_user_overrides(system, locale_xml);
        return called;
    }

    [[nodiscard]] gf_status clear_user_overrides(gf_object system) const noexcept {
        if (table_.struct_size < 104u || table_.clear_user_overrides == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.clear_user_overrides(system);
        return called;
    }

    [[nodiscard]] gf_status use_built_in_language(gf_object system, uint32_t built_in_only) const noexcept {
        if (table_.struct_size < 112u || table_.use_built_in_language == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.use_built_in_language(system, built_in_only);
        return called;
    }

    [[nodiscard]] gf_status export_template(gf_object system, gf_utf8_view language, char* buffer, uint64_t capacity,
                                            uint64_t* required) const noexcept {
        if (table_.struct_size < 120u || table_.export_template == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.export_template(system, language, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status read_field(gf_object system, gf_utf8_view stable_id, gf_locale_field field, char* buffer,
                                       uint64_t capacity, uint64_t* required, gf_locale_origin* origin) const noexcept {
        if (table_.struct_size < 128u || table_.read_field == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.read_field(system, stable_id, field, buffer, capacity, required, origin);
        return called;
    }

private:
    gf_help_table table_;
};

// gf_content_table, negotiated as GF_TABLE_CONTENT.
class ContentTable {
public:
    ContentTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(ContentTable& output) noexcept {
        gf_content_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_CONTENT, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = ContentTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static ContentTable adopt(const gf_content_table& adopted_table) noexcept {
        ContentTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_content_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status open_content(gf_object surface, uint32_t opaque, gf_content_sink* sink) const noexcept {
        if (table_.struct_size < 16u || table_.open_content == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.open_content(surface, opaque, sink);
        return called;
    }

    [[nodiscard]] gf_status close_content(gf_object surface) const noexcept {
        if (table_.struct_size < 24u || table_.close_content == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.close_content(surface);
        return called;
    }

    [[nodiscard]] gf_status start_program(gf_object surface, const gf_content_program* program) const noexcept {
        if (table_.struct_size < 32u || table_.start_program == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.start_program(surface, program);
        return called;
    }

    [[nodiscard]] gf_status retired_start_hosted() const noexcept {
        if (table_.struct_size < 40u || table_.retired_start_hosted == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.retired_start_hosted();
        return called;
    }

    [[nodiscard]] gf_status terminate(gf_object surface) const noexcept {
        if (table_.struct_size < 48u || table_.terminate == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.terminate(surface);
        return called;
    }

    [[nodiscard]] gf_status set_termination_grace(gf_object surface, uint64_t milliseconds) const noexcept {
        if (table_.struct_size < 56u || table_.set_termination_grace == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_termination_grace(surface, milliseconds);
        return called;
    }

    [[nodiscard]] gf_status set_stale_interval(gf_object surface, uint64_t milliseconds) const noexcept {
        if (table_.struct_size < 64u || table_.set_stale_interval == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_stale_interval(surface, milliseconds);
        return called;
    }

    [[nodiscard]] gf_status status(gf_object surface, gf_content_status* status) const noexcept {
        if (table_.struct_size < 72u || table_.status == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.status(surface, status);
        return called;
    }

    [[nodiscard]] gf_status failure(gf_object surface, char* buffer, uint64_t capacity,
                                    uint64_t* required) const noexcept {
        if (table_.struct_size < 80u || table_.failure == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.failure(surface, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status statistics(gf_object surface, gf_content_statistics* statistics) const noexcept {
        if (table_.struct_size < 88u || table_.statistics == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.statistics(surface, statistics);
        return called;
    }

    [[nodiscard]] gf_status request(gf_object surface, gf_content_request* request) const noexcept {
        if (table_.struct_size < 96u || table_.request == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.request(surface, request);
        return called;
    }

    [[nodiscard]] gf_status set_status_caption(gf_object surface, gf_content_status status,
                                               gf_utf8_view caption) const noexcept {
        if (table_.struct_size < 104u || table_.set_status_caption == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_status_caption(surface, status, caption);
        return called;
    }

    [[nodiscard]] gf_status set_semantics(gf_object surface, const gf_content_semantics* semantics) const noexcept {
        if (table_.struct_size < 112u || table_.set_semantics == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_semantics(surface, semantics);
        return called;
    }

    [[nodiscard]] gf_status program_running(gf_object surface, uint32_t* running) const noexcept {
        if (table_.struct_size < 120u || table_.program_running == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.program_running(surface, running);
        return called;
    }

    [[nodiscard]] gf_status retired_hosted_input() const noexcept {
        if (table_.struct_size < 128u || table_.retired_hosted_input == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.retired_hosted_input();
        return called;
    }

    [[nodiscard]] gf_status retired_hosted_support() const noexcept {
        if (table_.struct_size < 136u || table_.retired_hosted_support == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.retired_hosted_support();
        return called;
    }

    [[nodiscard]] gf_status sink_publish(gf_content_sink sink, const gf_content_frame* frame,
                                         gf_content_publish_result* result) const noexcept {
        if (table_.struct_size < 144u || table_.sink_publish == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.sink_publish(sink, frame, result);
        return called;
    }

    [[nodiscard]] gf_status sink_heartbeat(gf_content_sink sink) const noexcept {
        if (table_.struct_size < 152u || table_.sink_heartbeat == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.sink_heartbeat(sink);
        return called;
    }

    [[nodiscard]] gf_status sink_publish_semantics(gf_content_sink sink, const gf_content_semantics* semantics,
                                                   gf_content_semantics_result* outcome) const noexcept {
        if (table_.struct_size < 160u || table_.sink_publish_semantics == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.sink_publish_semantics(sink, semantics, outcome);
        return called;
    }

    [[nodiscard]] gf_status sink_request(gf_content_sink sink, gf_content_request* request) const noexcept {
        if (table_.struct_size < 168u || table_.sink_request == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.sink_request(sink, request);
        return called;
    }

    [[nodiscard]] gf_status sink_wait_for_request(gf_content_sink sink, uint64_t seen_generation, uint64_t timeout_ms,
                                                  gf_content_request* request) const noexcept {
        if (table_.struct_size < 176u || table_.sink_wait_for_request == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.sink_wait_for_request(sink, seen_generation, timeout_ms, request);
        return called;
    }

    [[nodiscard]] gf_status sink_state(gf_content_sink sink, uint32_t* revoked,
                                       uint32_t* stop_requested) const noexcept {
        if (table_.struct_size < 184u || table_.sink_state == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.sink_state(sink, revoked, stop_requested);
        return called;
    }

    [[nodiscard]] gf_status sink_statistics(gf_content_sink sink, gf_content_statistics* statistics) const noexcept {
        if (table_.struct_size < 192u || table_.sink_statistics == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.sink_statistics(sink, statistics);
        return called;
    }

    [[nodiscard]] gf_status sink_release(gf_content_sink sink) const noexcept {
        if (table_.struct_size < 200u || table_.sink_release == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.sink_release(sink);
        return called;
    }

    [[nodiscard]] gf_status program_sink(gf_content_sink* sink) const noexcept {
        if (table_.struct_size < 208u || table_.program_sink == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.program_sink(sink);
        return called;
    }

    [[nodiscard]] gf_status program_fail(gf_utf8_view message) const noexcept {
        if (table_.struct_size < 216u || table_.program_fail == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.program_fail(message);
        return called;
    }

    [[nodiscard]] gf_status editor_text_revision(gf_object editor, uint64_t* revision) const noexcept {
        if (table_.struct_size < 224u || table_.editor_text_revision == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_text_revision(editor, revision);
        return called;
    }

    [[nodiscard]] gf_status editor_text(gf_object editor, char* buffer, uint64_t capacity,
                                        uint64_t* required) const noexcept {
        if (table_.struct_size < 232u || table_.editor_text == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_text(editor, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status editor_set_text(gf_object editor, gf_utf8_view text) const noexcept {
        if (table_.struct_size < 240u || table_.editor_set_text == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_set_text(editor, text);
        return called;
    }

    [[nodiscard]] gf_status editor_submit_layout(gf_object editor, const gf_content_text_layout* layout,
                                                 gf_content_layout_result* result) const noexcept {
        if (table_.struct_size < 248u || table_.editor_submit_layout == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_submit_layout(editor, layout, result);
        return called;
    }

    [[nodiscard]] gf_status editor_layout_current(gf_object editor, uint32_t* current) const noexcept {
        if (table_.struct_size < 256u || table_.editor_layout_current == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_layout_current(editor, current);
        return called;
    }

    [[nodiscard]] gf_status editor_open_frames(gf_object editor, uint32_t opaque,
                                               gf_content_sink* sink) const noexcept {
        if (table_.struct_size < 264u || table_.editor_open_frames == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_open_frames(editor, opaque, sink);
        return called;
    }

    [[nodiscard]] gf_status editor_caret_rectangle(gf_object editor, uint32_t* present,
                                                   gf_logical_rect* rectangle) const noexcept {
        if (table_.struct_size < 272u || table_.editor_caret_rectangle == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_caret_rectangle(editor, present, rectangle);
        return called;
    }

    [[nodiscard]] gf_status editor_selection_rectangles(gf_object editor, gf_logical_rect* buffer, uint64_t capacity,
                                                        uint64_t* required) const noexcept {
        if (table_.struct_size < 280u || table_.editor_selection_rectangles == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_selection_rectangles(editor, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status editor_position_at(gf_object editor, gf_logical_point point,
                                               uint64_t* offset) const noexcept {
        if (table_.struct_size < 288u || table_.editor_position_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_position_at(editor, point, offset);
        return called;
    }

    [[nodiscard]] gf_status editor_set_draws_selection(gf_object editor, uint32_t draws) const noexcept {
        if (table_.struct_size < 296u || table_.editor_set_draws_selection == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_set_draws_selection(editor, draws);
        return called;
    }

    [[nodiscard]] gf_status editor_set_multiline(gf_object editor, uint32_t multiline) const noexcept {
        if (table_.struct_size < 304u || table_.editor_set_multiline == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_set_multiline(editor, multiline);
        return called;
    }

    [[nodiscard]] gf_status editor_set_read_only(gf_object editor, uint32_t read_only) const noexcept {
        if (table_.struct_size < 312u || table_.editor_set_read_only == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_set_read_only(editor, read_only);
        return called;
    }

    [[nodiscard]] gf_status editor_set_accepts_tab(gf_object editor, uint32_t accepts) const noexcept {
        if (table_.struct_size < 320u || table_.editor_set_accepts_tab == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_set_accepts_tab(editor, accepts);
        return called;
    }

    [[nodiscard]] gf_status editor_replace_selection(gf_object editor, gf_utf8_view replacement,
                                                     uint32_t* applied) const noexcept {
        if (table_.struct_size < 328u || table_.editor_replace_selection == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_replace_selection(editor, replacement, applied);
        return called;
    }

    [[nodiscard]] gf_status editor_delete_selection(gf_object editor, uint32_t* applied) const noexcept {
        if (table_.struct_size < 336u || table_.editor_delete_selection == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_delete_selection(editor, applied);
        return called;
    }

    [[nodiscard]] gf_status editor_composition_range(gf_object editor, uint32_t* present, uint64_t* start,
                                                     uint64_t* end) const noexcept {
        if (table_.struct_size < 344u || table_.editor_composition_range == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_composition_range(editor, present, start, end);
        return called;
    }

    [[nodiscard]] gf_status editor_caret_quad(gf_object editor, uint32_t* present,
                                              gf_content_quad* quad) const noexcept {
        if (table_.struct_size < 352u || table_.editor_caret_quad == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_caret_quad(editor, present, quad);
        return called;
    }

    [[nodiscard]] gf_status editor_selection_quads(gf_object editor, gf_content_quad* buffer, uint64_t capacity,
                                                   uint64_t* required) const noexcept {
        if (table_.struct_size < 360u || table_.editor_selection_quads == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_selection_quads(editor, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status editor_composition_quads(gf_object editor, gf_content_quad* buffer, uint64_t capacity,
                                                     uint64_t* required) const noexcept {
        if (table_.struct_size < 368u || table_.editor_composition_quads == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.editor_composition_quads(editor, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status program_diagnostics(gf_object surface, gf_managed_diagnostics* diagnostics) const noexcept {
        if (table_.struct_size < 376u || table_.program_diagnostics == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.program_diagnostics(surface, diagnostics);
        return called;
    }

private:
    gf_content_table table_;
};

// gf_list_view_table, negotiated as GF_TABLE_LIST_VIEW.
class ListViewTable {
public:
    ListViewTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(ListViewTable& output) noexcept {
        gf_list_view_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_LIST_VIEW, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = ListViewTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static ListViewTable adopt(const gf_list_view_table& adopted_table) noexcept {
        ListViewTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_list_view_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status column_count(gf_object view, uint64_t* count) const noexcept {
        if (table_.struct_size < 16u || table_.column_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.column_count(view, count);
        return called;
    }

    [[nodiscard]] gf_status column_at(gf_object view, uint64_t index, gf_list_view_column* column, char* text_buffer,
                                      uint64_t text_capacity, uint64_t* text_required) const noexcept {
        if (table_.struct_size < 24u || table_.column_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.column_at(view, index, column, text_buffer, text_capacity, text_required);
        return called;
    }

    [[nodiscard]] gf_status set_columns(gf_object view, const gf_list_view_column* columns,
                                        uint64_t count) const noexcept {
        if (table_.struct_size < 32u || table_.set_columns == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_columns(view, columns, count);
        return called;
    }

    [[nodiscard]] gf_status set_column_width(gf_object view, uint64_t column, double width) const noexcept {
        if (table_.struct_size < 40u || table_.set_column_width == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_column_width(view, column, width);
        return called;
    }

    [[nodiscard]] gf_status item_count(gf_object view, uint64_t* count) const noexcept {
        if (table_.struct_size < 48u || table_.item_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.item_count(view, count);
        return called;
    }

    [[nodiscard]] gf_status item_at(gf_object view, uint64_t index, gf_list_view_item* item, char* text_buffer,
                                    uint64_t text_capacity, uint64_t* text_required) const noexcept {
        if (table_.struct_size < 56u || table_.item_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.item_at(view, index, item, text_buffer, text_capacity, text_required);
        return called;
    }

    [[nodiscard]] gf_status item_sub_item(gf_object view, uint64_t index, uint64_t sub_item, char* buffer,
                                          uint64_t capacity, uint64_t* required) const noexcept {
        if (table_.struct_size < 64u || table_.item_sub_item == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.item_sub_item(view, index, sub_item, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status set_items(gf_object view, const gf_list_view_item* items, uint64_t count) const noexcept {
        if (table_.struct_size < 72u || table_.set_items == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_items(view, items, count);
        return called;
    }

    [[nodiscard]] gf_status index_of(gf_object view, gf_utf8_view item_id, uint64_t* index) const noexcept {
        if (table_.struct_size < 80u || table_.index_of == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.index_of(view, item_id, index);
        return called;
    }

    [[nodiscard]] gf_status set_item_checked(gf_object view, uint64_t index, uint32_t checked) const noexcept {
        if (table_.struct_size < 88u || table_.set_item_checked == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_item_checked(view, index, checked);
        return called;
    }

    [[nodiscard]] gf_status group_count(gf_object view, uint64_t* count) const noexcept {
        if (table_.struct_size < 96u || table_.group_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.group_count(view, count);
        return called;
    }

    [[nodiscard]] gf_status group_at(gf_object view, uint64_t index, gf_list_view_group* group, char* text_buffer,
                                     uint64_t text_capacity, uint64_t* text_required) const noexcept {
        if (table_.struct_size < 104u || table_.group_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.group_at(view, index, group, text_buffer, text_capacity, text_required);
        return called;
    }

    [[nodiscard]] gf_status set_groups(gf_object view, const gf_list_view_group* groups,
                                       uint64_t count) const noexcept {
        if (table_.struct_size < 112u || table_.set_groups == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_groups(view, groups, count);
        return called;
    }

    [[nodiscard]] gf_status selected_items(gf_object view, uint64_t* indices, uint64_t capacity,
                                           uint64_t* count) const noexcept {
        if (table_.struct_size < 120u || table_.selected_items == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.selected_items(view, indices, capacity, count);
        return called;
    }

    [[nodiscard]] gf_status set_selected(gf_object view, uint64_t index, uint32_t selected) const noexcept {
        if (table_.struct_size < 128u || table_.set_selected == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_selected(view, index, selected);
        return called;
    }

    [[nodiscard]] gf_status select_all(gf_object view) const noexcept {
        if (table_.struct_size < 136u || table_.select_all == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.select_all(view);
        return called;
    }

    [[nodiscard]] gf_status clear_selection(gf_object view) const noexcept {
        if (table_.struct_size < 144u || table_.clear_selection == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.clear_selection(view);
        return called;
    }

    [[nodiscard]] gf_status focused_item(gf_object view, int64_t* index) const noexcept {
        if (table_.struct_size < 152u || table_.focused_item == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.focused_item(view, index);
        return called;
    }

    [[nodiscard]] gf_status set_focused_item(gf_object view, int64_t index) const noexcept {
        if (table_.struct_size < 160u || table_.set_focused_item == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_focused_item(view, index);
        return called;
    }

    [[nodiscard]] gf_status ensure_visible(gf_object view, uint64_t index) const noexcept {
        if (table_.struct_size < 168u || table_.ensure_visible == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.ensure_visible(view, index);
        return called;
    }

    [[nodiscard]] gf_status set_sort_indicator(gf_object view, int64_t column,
                                               gf_list_view_sort_order order) const noexcept {
        if (table_.struct_size < 176u || table_.set_sort_indicator == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_sort_indicator(view, column, order);
        return called;
    }

    [[nodiscard]] gf_status sort_items(gf_object view, uint64_t column, gf_list_view_sort_order order) const noexcept {
        if (table_.struct_size < 184u || table_.sort_items == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.sort_items(view, column, order);
        return called;
    }

private:
    gf_list_view_table table_;
};

// gf_automation_table, negotiated as GF_TABLE_AUTOMATION.
class AutomationTable {
public:
    AutomationTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(AutomationTable& output) noexcept {
        gf_automation_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_AUTOMATION, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = AutomationTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static AutomationTable adopt(const gf_automation_table& adopted_table) noexcept {
        AutomationTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_automation_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status capability_built(uint32_t* built) const noexcept {
        if (table_.struct_size < 16u || table_.capability_built == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.capability_built(built);
        return called;
    }

    [[nodiscard]] gf_status set_window_drivable(gf_object window, uint32_t drivable) const noexcept {
        if (table_.struct_size < 24u || table_.set_window_drivable == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_window_drivable(window, drivable);
        return called;
    }

    [[nodiscard]] gf_status set_window_destructive(gf_object window, uint32_t destructive) const noexcept {
        if (table_.struct_size < 32u || table_.set_window_destructive == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_window_destructive(window, destructive);
        return called;
    }

    [[nodiscard]] gf_status set_action_destructive(gf_utf8_view stable_id, gf_automation_action action,
                                                   uint32_t destructive) const noexcept {
        if (table_.struct_size < 40u || table_.set_action_destructive == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_action_destructive(stable_id, action, destructive);
        return called;
    }

    [[nodiscard]] gf_status set_command_hidden(gf_utf8_view stable_id, uint32_t hidden) const noexcept {
        if (table_.struct_size < 48u || table_.set_command_hidden == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_command_hidden(stable_id, hidden);
        return called;
    }

    [[nodiscard]] gf_status require_user_step(gf_utf8_view stable_id, gf_utf8_view what) const noexcept {
        if (table_.struct_size < 56u || table_.require_user_step == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.require_user_step(stable_id, what);
        return called;
    }

    [[nodiscard]] gf_status complete_user_step(gf_utf8_view stable_id) const noexcept {
        if (table_.struct_size < 64u || table_.complete_user_step == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.complete_user_step(stable_id);
        return called;
    }

    [[nodiscard]] gf_status user_step_pending(gf_utf8_view stable_id, uint32_t* pending) const noexcept {
        if (table_.struct_size < 72u || table_.user_step_pending == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.user_step_pending(stable_id, pending);
        return called;
    }

    [[nodiscard]] gf_status set_clipboard_readable(uint32_t readable) const noexcept {
        if (table_.struct_size < 80u || table_.set_clipboard_readable == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_clipboard_readable(readable);
        return called;
    }

    [[nodiscard]] gf_status set_identity(gf_utf8_view identity) const noexcept {
        if (table_.struct_size < 88u || table_.set_identity == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_identity(identity);
        return called;
    }

    [[nodiscard]] gf_status register_tool(const gf_automation_tool* tool) const noexcept {
        if (table_.struct_size < 96u || table_.register_tool == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.register_tool(tool);
        return called;
    }

    [[nodiscard]] gf_status unregister_tool(gf_utf8_view name) const noexcept {
        if (table_.struct_size < 104u || table_.unregister_tool == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.unregister_tool(name);
        return called;
    }

    [[nodiscard]] gf_status reply_text(void* reply, gf_utf8_view text) const noexcept {
        if (table_.struct_size < 112u || table_.reply_text == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.reply_text(reply, text);
        return called;
    }

    [[nodiscard]] gf_status reply_structured(void* reply, gf_utf8_view json) const noexcept {
        if (table_.struct_size < 120u || table_.reply_structured == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.reply_structured(reply, json);
        return called;
    }

    [[nodiscard]] gf_status reply_image(void* reply, const uint8_t* bytes, uint64_t count,
                                        gf_utf8_view mime_type) const noexcept {
        if (table_.struct_size < 128u || table_.reply_image == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.reply_image(reply, bytes, count, mime_type);
        return called;
    }

    [[nodiscard]] gf_status reply_fail(void* reply, gf_automation_tool_error error, gf_utf8_view message,
                                       gf_utf8_view hint) const noexcept {
        if (table_.struct_size < 136u || table_.reply_fail == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.reply_fail(reply, error, message, hint);
        return called;
    }

    [[nodiscard]] gf_status register_inspect_section(const gf_automation_inspect_section* section) const noexcept {
        if (table_.struct_size < 144u || table_.register_inspect_section == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.register_inspect_section(section);
        return called;
    }

    [[nodiscard]] gf_status unregister_inspect_section(gf_utf8_view name) const noexcept {
        if (table_.struct_size < 152u || table_.unregister_inspect_section == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.unregister_inspect_section(name);
        return called;
    }

    [[nodiscard]] gf_status inspect_append(void* text, gf_utf8_view utf8) const noexcept {
        if (table_.struct_size < 160u || table_.inspect_append == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.inspect_append(text, utf8);
        return called;
    }

    [[nodiscard]] gf_status reply_cancelled(void* reply, uint32_t* cancelled) const noexcept {
        if (table_.struct_size < 168u || table_.reply_cancelled == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.reply_cancelled(reply, cancelled);
        return called;
    }

private:
    gf_automation_table table_;
};

// gf_settings_table, negotiated as GF_TABLE_SETTINGS.
class SettingsTable {
public:
    SettingsTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(SettingsTable& output) noexcept {
        gf_settings_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_SETTINGS, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = SettingsTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static SettingsTable adopt(const gf_settings_table& adopted_table) noexcept {
        SettingsTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_settings_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status open(const gf_settings_plan* plan, gf_object* settings) const noexcept {
        if (table_.struct_size < 16u || table_.open == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.open(plan, settings);
        return called;
    }

    [[nodiscard]] gf_status boolean(gf_object settings, gf_utf8_view key, uint32_t* value) const noexcept {
        if (table_.struct_size < 24u || table_.boolean == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.boolean(settings, key, value);
        return called;
    }

    [[nodiscard]] gf_status set_boolean(gf_object settings, gf_utf8_view key, uint32_t value) const noexcept {
        if (table_.struct_size < 32u || table_.set_boolean == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_boolean(settings, key, value);
        return called;
    }

    [[nodiscard]] gf_status integer(gf_object settings, gf_utf8_view key, int64_t* value) const noexcept {
        if (table_.struct_size < 40u || table_.integer == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.integer(settings, key, value);
        return called;
    }

    [[nodiscard]] gf_status set_integer(gf_object settings, gf_utf8_view key, int64_t value) const noexcept {
        if (table_.struct_size < 48u || table_.set_integer == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_integer(settings, key, value);
        return called;
    }

    [[nodiscard]] gf_status real(gf_object settings, gf_utf8_view key, double* value) const noexcept {
        if (table_.struct_size < 56u || table_.real == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.real(settings, key, value);
        return called;
    }

    [[nodiscard]] gf_status set_real(gf_object settings, gf_utf8_view key, double value) const noexcept {
        if (table_.struct_size < 64u || table_.set_real == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_real(settings, key, value);
        return called;
    }

    [[nodiscard]] gf_status text(gf_object settings, gf_utf8_view key, char* buffer, uint64_t capacity,
                                 uint64_t* required) const noexcept {
        if (table_.struct_size < 72u || table_.text == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.text(settings, key, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status set_text(gf_object settings, gf_utf8_view key, gf_utf8_view value) const noexcept {
        if (table_.struct_size < 80u || table_.set_text == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_text(settings, key, value);
        return called;
    }

    [[nodiscard]] gf_status item_count(gf_object settings, gf_utf8_view key, uint64_t* count) const noexcept {
        if (table_.struct_size < 88u || table_.item_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.item_count(settings, key, count);
        return called;
    }

    [[nodiscard]] gf_status item_at(gf_object settings, gf_utf8_view key, uint64_t index, char* buffer,
                                    uint64_t capacity, uint64_t* required) const noexcept {
        if (table_.struct_size < 96u || table_.item_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.item_at(settings, key, index, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status set_items(gf_object settings, gf_utf8_view key, const gf_utf8_view* items,
                                      uint64_t count) const noexcept {
        if (table_.struct_size < 104u || table_.set_items == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_items(settings, key, items, count);
        return called;
    }

    [[nodiscard]] gf_status reset(gf_object settings, gf_utf8_view key) const noexcept {
        if (table_.struct_size < 112u || table_.reset == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.reset(settings, key);
        return called;
    }

    [[nodiscard]] gf_status window_placement(gf_object settings, gf_utf8_view name, gf_window_placement* placement,
                                             char* text_buffer, uint64_t text_capacity,
                                             uint64_t* text_required) const noexcept {
        if (table_.struct_size < 120u || table_.window_placement == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.window_placement(settings, name, placement, text_buffer, text_capacity,
                                                         text_required);
        return called;
    }

    [[nodiscard]] gf_status set_window_placement(gf_object settings, gf_utf8_view name,
                                                 const gf_window_placement* placement) const noexcept {
        if (table_.struct_size < 128u || table_.set_window_placement == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.set_window_placement(settings, name, placement);
        return called;
    }

    [[nodiscard]] gf_status keep_grid_layout(gf_object settings, gf_utf8_view name, gf_object grid) const noexcept {
        if (table_.struct_size < 136u || table_.keep_grid_layout == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.keep_grid_layout(settings, name, grid);
        return called;
    }

    [[nodiscard]] gf_status restore_grid_layout(gf_object settings, gf_utf8_view name, gf_object grid,
                                                uint32_t* restored) const noexcept {
        if (table_.struct_size < 144u || table_.restore_grid_layout == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.restore_grid_layout(settings, name, grid, restored);
        return called;
    }

    [[nodiscard]] gf_status keep_dock_layout(gf_object settings, gf_utf8_view name,
                                             gf_object workspace) const noexcept {
        if (table_.struct_size < 152u || table_.keep_dock_layout == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.keep_dock_layout(settings, name, workspace);
        return called;
    }

    [[nodiscard]] gf_status restore_dock_layout(gf_object settings, gf_utf8_view name, gf_object workspace,
                                                uint32_t* restored) const noexcept {
        if (table_.struct_size < 160u || table_.restore_dock_layout == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.restore_dock_layout(settings, name, workspace, restored);
        return called;
    }

    [[nodiscard]] gf_status recent_file_count(gf_object settings, gf_utf8_view name, uint64_t* count) const noexcept {
        if (table_.struct_size < 168u || table_.recent_file_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.recent_file_count(settings, name, count);
        return called;
    }

    [[nodiscard]] gf_status recent_file_at(gf_object settings, gf_utf8_view name, uint64_t index, char* buffer,
                                           uint64_t capacity, uint64_t* required) const noexcept {
        if (table_.struct_size < 176u || table_.recent_file_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.recent_file_at(settings, name, index, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status add_recent_file(gf_object settings, gf_utf8_view name, gf_utf8_view path) const noexcept {
        if (table_.struct_size < 184u || table_.add_recent_file == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.add_recent_file(settings, name, path);
        return called;
    }

    [[nodiscard]] gf_status remove_recent_file(gf_object settings, gf_utf8_view name,
                                               gf_utf8_view path) const noexcept {
        if (table_.struct_size < 192u || table_.remove_recent_file == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.remove_recent_file(settings, name, path);
        return called;
    }

    [[nodiscard]] gf_status clear_recent_files(gf_object settings, gf_utf8_view name) const noexcept {
        if (table_.struct_size < 200u || table_.clear_recent_files == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.clear_recent_files(settings, name);
        return called;
    }

    [[nodiscard]] gf_status save(gf_object settings) const noexcept {
        if (table_.struct_size < 208u || table_.save == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.save(settings);
        return called;
    }

    [[nodiscard]] gf_status reload_if_changed(gf_object settings, uint32_t* adopted) const noexcept {
        if (table_.struct_size < 216u || table_.reload_if_changed == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.reload_if_changed(settings, adopted);
        return called;
    }

    [[nodiscard]] gf_status finish(gf_object settings) const noexcept {
        if (table_.struct_size < 224u || table_.finish == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.finish(settings);
        return called;
    }

    [[nodiscard]] gf_status conflict_count(gf_object settings, uint64_t* count) const noexcept {
        if (table_.struct_size < 232u || table_.conflict_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.conflict_count(settings, count);
        return called;
    }

    [[nodiscard]] gf_status resolve_conflicts(gf_object settings, gf_settings_resolution resolution) const noexcept {
        if (table_.struct_size < 240u || table_.resolve_conflicts == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.resolve_conflicts(settings, resolution);
        return called;
    }

    [[nodiscard]] gf_status conflict_copy_count(gf_object settings, uint64_t* count) const noexcept {
        if (table_.struct_size < 248u || table_.conflict_copy_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.conflict_copy_count(settings, count);
        return called;
    }

    [[nodiscard]] gf_status adopt_conflict_copies(gf_object settings) const noexcept {
        if (table_.struct_size < 256u || table_.adopt_conflict_copies == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.adopt_conflict_copies(settings);
        return called;
    }

    [[nodiscard]] gf_status discard_conflict_copies(gf_object settings) const noexcept {
        if (table_.struct_size < 264u || table_.discard_conflict_copies == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.discard_conflict_copies(settings);
        return called;
    }

    [[nodiscard]] gf_status diagnostic_count(gf_object settings, uint64_t* count) const noexcept {
        if (table_.struct_size < 272u || table_.diagnostic_count == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.diagnostic_count(settings, count);
        return called;
    }

    [[nodiscard]] gf_status diagnostic_at(gf_object settings, uint64_t index, gf_settings_diagnostic* diagnostic,
                                          char* text_buffer, uint64_t text_capacity,
                                          uint64_t* text_required) const noexcept {
        if (table_.struct_size < 280u || table_.diagnostic_at == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.diagnostic_at(settings, index, diagnostic, text_buffer, text_capacity,
                                                      text_required);
        return called;
    }

    [[nodiscard]] gf_status follow_activation(gf_object settings, gf_object window) const noexcept {
        if (table_.struct_size < 288u || table_.follow_activation == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.follow_activation(settings, window);
        return called;
    }

    [[nodiscard]] gf_status stop_following(gf_object settings) const noexcept {
        if (table_.struct_size < 296u || table_.stop_following == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.stop_following(settings);
        return called;
    }

private:
    gf_settings_table table_;
};

// gf_audio_table, negotiated as GF_TABLE_AUDIO.
class AudioTable {
public:
    AudioTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(AudioTable& output) noexcept {
        gf_audio_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_AUDIO, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = AudioTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static AudioTable adopt(const gf_audio_table& adopted_table) noexcept {
        AudioTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_audio_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status backend_built(gf_audio_backend backend, uint32_t* built) const noexcept {
        if (table_.struct_size < 16u || table_.backend_built == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.backend_built(backend, built);
        return called;
    }

    [[nodiscard]] gf_status backend_name(gf_audio_backend backend, char* buffer, uint64_t capacity,
                                         uint64_t* required) const noexcept {
        if (table_.struct_size < 24u || table_.backend_name == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.backend_name(backend, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status list_devices(gf_audio_backend backend, gf_audio_device* devices, uint64_t device_capacity,
                                         uint64_t* device_count, char* text_buffer, uint64_t text_capacity,
                                         uint64_t* text_required, uint32_t* truncated) const noexcept {
        if (table_.struct_size < 32u || table_.list_devices == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.list_devices(backend, devices, device_capacity, device_count, text_buffer,
                                                     text_capacity, text_required, truncated);
        return called;
    }

    [[nodiscard]] gf_status open_stream(const gf_audio_stream_config* config,
                                        const gf_audio_stream_callbacks* callbacks,
                                        gf_audio_stream* stream) const noexcept {
        if (table_.struct_size < 40u || table_.open_stream == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.open_stream(config, callbacks, stream);
        return called;
    }

    [[nodiscard]] gf_status open_blocking_stream(const gf_audio_stream_config* config,
                                                 gf_audio_stream* stream) const noexcept {
        if (table_.struct_size < 48u || table_.open_blocking_stream == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.open_blocking_stream(config, stream);
        return called;
    }

    [[nodiscard]] gf_status start(gf_audio_stream stream) const noexcept {
        if (table_.struct_size < 56u || table_.start == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.start(stream);
        return called;
    }

    [[nodiscard]] gf_status stop(gf_audio_stream stream) const noexcept {
        if (table_.struct_size < 64u || table_.stop == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.stop(stream);
        return called;
    }

    [[nodiscard]] gf_status abort(gf_audio_stream stream) const noexcept {
        if (table_.struct_size < 72u || table_.abort == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.abort(stream);
        return called;
    }

    [[nodiscard]] gf_status close(gf_audio_stream stream) const noexcept {
        if (table_.struct_size < 80u || table_.close == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.close(stream);
        return called;
    }

    [[nodiscard]] gf_status state(gf_audio_stream stream, gf_audio_stream_state* state) const noexcept {
        if (table_.struct_size < 88u || table_.state == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.state(stream, state);
        return called;
    }

    [[nodiscard]] gf_status facts(gf_audio_stream stream, gf_audio_stream_facts* facts) const noexcept {
        if (table_.struct_size < 96u || table_.facts == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.facts(stream, facts);
        return called;
    }

    [[nodiscard]] gf_status counters(gf_audio_stream stream, gf_audio_stream_counters* counters) const noexcept {
        if (table_.struct_size < 104u || table_.counters == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.counters(stream, counters);
        return called;
    }

    [[nodiscard]] gf_status write(gf_audio_stream stream, const float* frames, uint64_t frame_count,
                                  int64_t timeout_nanoseconds, uint64_t* written) const noexcept {
        if (table_.struct_size < 112u || table_.write == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.write(stream, frames, frame_count, timeout_nanoseconds, written);
        return called;
    }

    [[nodiscard]] gf_status read(gf_audio_stream stream, float* frames, uint64_t frame_count,
                                 int64_t timeout_nanoseconds, uint64_t* read) const noexcept {
        if (table_.struct_size < 120u || table_.read == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.read(stream, frames, frame_count, timeout_nanoseconds, read);
        return called;
    }

    [[nodiscard]] gf_status writable_frames(gf_audio_stream stream, uint64_t* frames) const noexcept {
        if (table_.struct_size < 128u || table_.writable_frames == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.writable_frames(stream, frames);
        return called;
    }

    [[nodiscard]] gf_status readable_frames(gf_audio_stream stream, uint64_t* frames) const noexcept {
        if (table_.struct_size < 136u || table_.readable_frames == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.readable_frames(stream, frames);
        return called;
    }

private:
    gf_audio_table table_;
};

// gf_windows_paint_endpoint_table, negotiated as GF_TABLE_WINDOWS_PAINT_ENDPOINT.
class WindowsPaintEndpointTable {
public:
    WindowsPaintEndpointTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(WindowsPaintEndpointTable& output) noexcept {
        gf_windows_paint_endpoint_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_WINDOWS_PAINT_ENDPOINT, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = WindowsPaintEndpointTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static WindowsPaintEndpointTable adopt(
        const gf_windows_paint_endpoint_table& adopted_table) noexcept {
        WindowsPaintEndpointTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_windows_paint_endpoint_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status acquire(gf_object control, uint32_t width, uint32_t height, gf_paint_endpoint* endpoint,
                                    uint64_t* compatibility_handle) const noexcept {
        if (table_.struct_size < 16u || table_.acquire == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.acquire(control, width, height, endpoint, compatibility_handle);
        return called;
    }

    [[nodiscard]] gf_status configure(gf_paint_endpoint endpoint, uint32_t width, uint32_t height) const noexcept {
        if (table_.struct_size < 24u || table_.configure == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.configure(endpoint, width, height);
        return called;
    }

    [[nodiscard]] gf_status touch(gf_paint_endpoint endpoint, uint32_t explicit_boundary) const noexcept {
        if (table_.struct_size < 32u || table_.touch == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.touch(endpoint, explicit_boundary);
        return called;
    }

    [[nodiscard]] gf_status drain(gf_paint_endpoint endpoint) const noexcept {
        if (table_.struct_size < 40u || table_.drain == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.drain(endpoint);
        return called;
    }

    [[nodiscard]] gf_status snapshot(gf_paint_endpoint endpoint, char* buffer, uint64_t capacity,
                                     uint64_t* required) const noexcept {
        if (table_.struct_size < 48u || table_.snapshot == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.snapshot(endpoint, buffer, capacity, required);
        return called;
    }

    [[nodiscard]] gf_status submit_bgra(uint64_t compatibility_handle, uint32_t width, uint32_t height,
                                        uint64_t row_bytes, const uint8_t* pixels) const noexcept {
        if (table_.struct_size < 56u || table_.submit_bgra == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.submit_bgra(compatibility_handle, width, height, row_bytes, pixels);
        return called;
    }

    [[nodiscard]] gf_status release(gf_paint_endpoint endpoint) const noexcept {
        if (table_.struct_size < 64u || table_.release == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.release(endpoint);
        return called;
    }

    [[nodiscard]] gf_status get_dc(uint64_t compatibility_handle, uint64_t* device_context) const noexcept {
        if (table_.struct_size < 72u || table_.get_dc == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.get_dc(compatibility_handle, device_context);
        return called;
    }

    [[nodiscard]] gf_status release_dc(uint64_t compatibility_handle, uint64_t device_context) const noexcept {
        if (table_.struct_size < 80u || table_.release_dc == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.release_dc(compatibility_handle, device_context);
        return called;
    }

    [[nodiscard]] gf_status publish_dc(uint64_t device_context) const noexcept {
        if (table_.struct_size < 88u || table_.publish_dc == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.publish_dc(device_context);
        return called;
    }

    [[nodiscard]] gf_status begin_write(uint64_t device_context, gf_paint_write_lease* lease) const noexcept {
        if (table_.struct_size < 96u || table_.begin_write == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.begin_write(device_context, lease);
        return called;
    }

    [[nodiscard]] gf_status end_write(gf_paint_write_lease lease, uint32_t publish) const noexcept {
        if (table_.struct_size < 104u || table_.end_write == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.end_write(lease, publish);
        return called;
    }

private:
    gf_windows_paint_endpoint_table table_;
};

// gf_classes_table, negotiated as GF_TABLE_CLASSES.
class ClassesTable {
public:
    ClassesTable() noexcept : table_{} {}

    // Negotiates the table at the header's version into output; a refusal
    // leaves output serving nothing.
    [[nodiscard]] static gf_status negotiate(ClassesTable& output) noexcept {
        gf_classes_table negotiated_table{};
        const gf_status negotiated = gf_abi_get_table(GF_TABLE_CLASSES, GF_ABI_MAJOR, GF_ABI_MINOR,
                                                      &negotiated_table, sizeof(negotiated_table));
        if (negotiated != GF_STATUS_OK) {
            output = ClassesTable{};
            return negotiated;
        }
        output.table_ = negotiated_table;
        return GF_STATUS_OK;
    }

    // A table the caller negotiated through gf_abi_get_table.
    [[nodiscard]] static ClassesTable adopt(const gf_classes_table& adopted_table) noexcept {
        ClassesTable adopted;
        adopted.table_ = adopted_table;
        return adopted;
    }

    [[nodiscard]] const gf_classes_table& c_table() const noexcept { return table_; }

    [[nodiscard]] gf_status create(const gf_class_header* table, gf_utf8_view stable_id, void* instance,
                                   gf_object* object) const noexcept {
        if (table_.struct_size < 16u || table_.create == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.create(table, stable_id, instance, object);
        return called;
    }

    [[nodiscard]] gf_status base_raiser(gf_class_id class_id, uint32_t entry, gf_base_raiser* raiser) const noexcept {
        if (table_.struct_size < 24u || table_.base_raiser == nullptr) {
            return GF_STATUS_UNSUPPORTED_VERSION;
        }
        const gf_status called = table_.base_raiser(class_id, entry, raiser);
        return called;
    }

private:
    gf_classes_table table_;
};

// One reference to a library object, released (objects.release) when the
// owner goes or resets. The ObjectsTable it borrows must outlive it.
class ObjectReference {
public:
    ObjectReference() noexcept : objects_(nullptr), object_(0u) {}
    ObjectReference(const ObjectsTable& objects, gf_object object) noexcept : objects_(&objects), object_(object) {}
    ObjectReference(const ObjectReference& other) = delete;
    ObjectReference& operator=(const ObjectReference& other) = delete;
    ObjectReference(ObjectReference&& other) noexcept : objects_(other.objects_), object_(other.object_) {
        other.objects_ = nullptr;
        other.object_ = 0u;
    }
    // Takes other's reference before it lets go of its own, so a
    // release that ends this owner (a callback's release deleting it)
    // finds nothing left to write.
    ObjectReference& operator=(ObjectReference&& other) noexcept {
        if (this != &other) {
            const ObjectsTable* const previous_table = objects_;
            const gf_object previous = object_;
            objects_ = other.objects_;
            object_ = other.object_;
            other.objects_ = nullptr;
            other.object_ = 0u;
            if (previous_table != nullptr && previous != 0u) {
                (void)(*previous_table).release(previous);
            }
        }
        return *this;
    }
    ~ObjectReference() { (void)(*this).reset(); }

    [[nodiscard]] gf_object get() const noexcept { return object_; }

    // Gives the reference to the caller without releasing it.
    [[nodiscard]] gf_object detach() noexcept {
        const gf_object detached = object_;
        objects_ = nullptr;
        object_ = 0u;
        return detached;
    }

    // Releases the reference now; GF_STATUS_OK when there was none. The owner
    // is empty afterwards whatever release answered.
    // The owner is emptied before the call (A-gf-abi-01-F4): the release
    // may end subscriptions whose callbacks' release destroys this owner.
    gf_status reset() noexcept {
        const ObjectsTable* const objects = objects_;
        const gf_object object = object_;
        objects_ = nullptr;
        object_ = 0u;
        if (objects == nullptr || object == 0u) {
            return GF_STATUS_OK;
        }
        const gf_status released = (*objects).release(object);
        return released;
    }

private:
    const ObjectsTable* objects_;
    gf_object object_;
};

// One subscription, disconnected (events.disconnect) when the owner goes or
// resets. The EventsTable it borrows must outlive it.
class SubscriptionReference {
public:
    SubscriptionReference() noexcept : events_(nullptr), subscription_(0u) {}
    SubscriptionReference(const EventsTable& events, gf_subscription subscription) noexcept
        : events_(&events), subscription_(subscription) {}
    SubscriptionReference(const SubscriptionReference& other) = delete;
    SubscriptionReference& operator=(const SubscriptionReference& other) = delete;
    SubscriptionReference(SubscriptionReference&& other) noexcept
        : events_(other.events_), subscription_(other.subscription_) {
        other.events_ = nullptr;
        other.subscription_ = 0u;
    }
    // Takes other's subscription before it lets go of its own, so a
    // disconnect that ends this owner (a callback's release deleting it)
    // finds nothing left to write.
    SubscriptionReference& operator=(SubscriptionReference&& other) noexcept {
        if (this != &other) {
            const EventsTable* const previous_table = events_;
            const gf_subscription previous = subscription_;
            events_ = other.events_;
            subscription_ = other.subscription_;
            other.events_ = nullptr;
            other.subscription_ = 0u;
            if (previous_table != nullptr && previous != 0u) {
                (void)(*previous_table).disconnect(previous);
            }
        }
        return *this;
    }
    ~SubscriptionReference() { (void)(*this).reset(); }

    [[nodiscard]] gf_subscription get() const noexcept { return subscription_; }

    // Disconnects now; GF_STATUS_OK when there was nothing to disconnect. The
    // owner is empty afterwards whatever disconnect answered.
    // The owner is emptied before the call (A-gf-abi-01-F4): disconnect
    // runs the callback's release, which may destroy this owner.
    gf_status reset() noexcept {
        const EventsTable* const events = events_;
        const gf_subscription subscription = subscription_;
        events_ = nullptr;
        subscription_ = 0u;
        if (events == nullptr || subscription == 0u) {
            return GF_STATUS_OK;
        }
        const gf_status disconnected = (*events).disconnect(subscription);
        return disconnected;
    }

private:
    const EventsTable* events_;
    gf_subscription subscription_;
};

} // namespace gui_forms::abi
#include "gui_forms/c/gf_c_shield_end.h"
