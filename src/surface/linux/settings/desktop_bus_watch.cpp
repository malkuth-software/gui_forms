#include "desktop_bus_watch.hpp"

namespace gui_forms::host::linux_detail {
namespace {

using stxlib::Byte;
using stxlib::TextView;
using stxlib::Vector;
namespace dbus = stxlib::dbus;

constexpr TextView portal_name = "org.freedesktop.portal.Desktop";
constexpr TextView portal_path = "/org/freedesktop/portal/desktop";
constexpr TextView portal_interface = "org.freedesktop.portal.Settings";
constexpr TextView appearance_namespace = "org.freedesktop.appearance";
constexpr TextView status_name = "org.a11y.Bus";
constexpr TextView status_path = "/org/a11y/bus";
constexpr TextView status_interface = "org.a11y.Status";
constexpr TextView properties_interface = "org.freedesktop.DBus.Properties";

bool same_flag(const std::optional<bool>& left, const std::optional<bool>& right) noexcept {
    const bool same = left.has_value() == right.has_value() && (!left.has_value() || *left == *right);
    return same;
}

bool same_appearance(const PortalAppearance& left, const PortalAppearance& right) noexcept {
    const bool same = same_flag(left.high_contrast, right.high_contrast) &&
                      same_flag(left.dark_scheme, right.dark_scheme) &&
                      same_flag(left.reduced_motion, right.reduced_motion);
    return same;
}

} // namespace

DesktopBusWatch::DesktopBusWatch(LinuxDesktopBus& bus) noexcept : bus_(bus) {
    dbus::Bus& session = bus_.session();
    if (!session.open_now()) {
        return;
    }
    // The portal: its appearance namespace now, and each change. Starting
    // the portal is allowed: it is the desktop's settings service.
    Vector<Byte> namespaces{};
    dbus::Writer writer(namespaces);
    writer.begin_array("s");
    writer.string(appearance_namespace);
    writer.end_array();
    if (!writer.failed()) {
        const dbus::CallTarget target{portal_name, portal_path, portal_interface, "ReadAll"};
        const stxlib::OperationResult<stxlib::u32> called = session.call(
            target, writer.signature_written(), namespaces.view(), dbus::ReplyHandler{this, &portal_read}, 0U);
        portal_call_ = called.succeeded() ? *called.value() : 0U;
    }
    dbus::SignalRule portal_rule{};
    portal_rule.sender = portal_name;
    portal_rule.path = portal_path;
    portal_rule.interface = portal_interface;
    portal_rule.member = "SettingChanged";
    portal_rule.first_argument = appearance_namespace;
    const stxlib::OperationResult<stxlib::u32> portal_watched =
        session.watch(portal_rule, dbus::SignalHandler{this, &portal_changed});
    portal_watch_ = portal_watched.succeeded() ? *portal_watched.value() : 0U;
    // The accessibility status, without starting the accessibility bus:
    // where it is not running, no assistive technology is.
    Vector<Byte> interface{};
    dbus::Writer status_writer(interface);
    status_writer.string(status_interface);
    if (!status_writer.failed()) {
        const dbus::CallTarget target{status_name, status_path, properties_interface, "GetAll"};
        const stxlib::OperationResult<stxlib::u32> called =
            session.call(target, status_writer.signature_written(), interface.view(),
                         dbus::ReplyHandler{this, &status_read}, dbus::message_flag::no_auto_start);
        status_call_ = called.succeeded() ? *called.value() : 0U;
    }
    dbus::SignalRule status_rule{};
    status_rule.sender = status_name;
    status_rule.path = status_path;
    status_rule.interface = properties_interface;
    status_rule.member = "PropertiesChanged";
    status_rule.first_argument = status_interface;
    const stxlib::OperationResult<stxlib::u32> status_watched =
        session.watch(status_rule, dbus::SignalHandler{this, &status_changed});
    status_watch_ = status_watched.succeeded() ? *status_watched.value() : 0U;
}

DesktopBusWatch::~DesktopBusWatch() {
    dbus::Bus& session = bus_.session();
    // Nothing reaches this watch after it goes: its calls are forgotten
    // and its rules removed.
    if (portal_call_ != 0U) {
        session.forget(portal_call_);
    }
    if (status_call_ != 0U) {
        session.forget(status_call_);
    }
    if (portal_watch_ != 0U) {
        session.unwatch(portal_watch_);
    }
    if (status_watch_ != 0U) {
        session.unwatch(status_watch_);
    }
}

bool DesktopBusWatch::take_changed() noexcept {
    const bool changed = changed_;
    changed_ = false;
    return changed;
}

void DesktopBusWatch::take_appearance(const PortalAppearance& read) noexcept {
    if (same_appearance(read, appearance_)) {
        return;
    }
    appearance_ = read;
    changed_ = true;
}

void DesktopBusWatch::take_status(const AccessibilityStatus& read) noexcept {
    const bool was = status_.active();
    status_ = read;
    if (status_.active() != was) {
        changed_ = true;
    }
}

void DesktopBusWatch::portal_read(void* const context, const dbus::Incoming& reply) noexcept {
    DesktopBusWatch& watch = *static_cast<DesktopBusWatch*>(context);
    watch.portal_call_ = 0U;
    // An error (no portal, an old one without ReadAll): the values stay.
    if ((*reply.header).type != dbus::MessageType::method_return) {
        return;
    }
    PortalAppearance read = watch.appearance_;
    if (read_portal_settings(reply.body(), read)) {
        watch.take_appearance(read);
    }
}

void DesktopBusWatch::portal_changed(void* const context, const dbus::Incoming& signal) noexcept {
    DesktopBusWatch& watch = *static_cast<DesktopBusWatch*>(context);
    PortalAppearance read = watch.appearance_;
    if (read_portal_setting_changed(signal.body(), read)) {
        watch.take_appearance(read);
    }
}

void DesktopBusWatch::status_read(void* const context, const dbus::Incoming& reply) noexcept {
    DesktopBusWatch& watch = *static_cast<DesktopBusWatch*>(context);
    watch.status_call_ = 0U;
    if ((*reply.header).type != dbus::MessageType::method_return) {
        return;
    }
    AccessibilityStatus read = watch.status_;
    if (read_accessibility_status(reply.body(), read)) {
        watch.take_status(read);
    }
}

void DesktopBusWatch::status_changed(void* const context, const dbus::Incoming& signal) noexcept {
    DesktopBusWatch& watch = *static_cast<DesktopBusWatch*>(context);
    AccessibilityStatus read = watch.status_;
    if (read_accessibility_status_changed(signal.body(), read)) {
        watch.take_status(read);
    }
}

} // namespace gui_forms::host::linux_detail
