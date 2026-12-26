#include "core/ShortcutInhibitor.h"

#if defined(FRAGMAN_HAS_SHORTCUT_INHIBITOR)

#include <QGuiApplication>
#include <QWindow>
#include <qpa/qplatformnativeinterface.h>

#include <wayland-client.h>

#include <cstdint>
#include <cstring>

namespace fragman::shortcut_inhibitor {

namespace {

// keyboard-shortcuts-inhibit-unstable-v1
extern const wl_interface kInhibitorInterface;

const wl_interface* kInhibitTypes[] = {&kInhibitorInterface, &wl_surface_interface, &wl_seat_interface};
const wl_message kManagerRequests[] = {{"destroy", "", nullptr}, {"inhibit_shortcuts", "noo", kInhibitTypes}};
const wl_message kInhibitorRequests[] = {{"destroy", "", nullptr}};
const wl_message kInhibitorEvents[] = {{"active", "", nullptr}, {"inactive", "", nullptr}};
const wl_interface kManagerInterface{"zwp_keyboard_shortcuts_inhibit_manager_v1", 1, 2, kManagerRequests, 0, nullptr};
const wl_interface kInhibitorInterface{"zwp_keyboard_shortcuts_inhibitor_v1", 1, 1, kInhibitorRequests, 2, kInhibitorEvents};

constexpr std::uint32_t kDestroy = 0;
constexpr std::uint32_t kInhibit = 1;

wl_proxy* g_inhibitor = nullptr;

wl_proxy* bindManager(wl_display* display)
{
    wl_event_queue* queue = wl_display_create_queue(display);
    auto* wrapper = static_cast<wl_display*>(wl_proxy_create_wrapper(display));
    wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(wrapper), queue);
    wl_registry* registry = wl_display_get_registry(wrapper);
    wl_proxy_wrapper_destroy(wrapper);

    static constexpr wl_registry_listener kListener{
        [](void* data, wl_registry* source, std::uint32_t name, const char* interface, std::uint32_t) {
            if (std::strcmp(interface, kManagerInterface.name) == 0) {
                *static_cast<wl_proxy**>(data) =
                    static_cast<wl_proxy*>(wl_registry_bind(source, name, &kManagerInterface, 1));
            }
        },
        [](void*, wl_registry*, std::uint32_t) {},
    };
    wl_proxy* manager = nullptr;
    wl_registry_add_listener(registry, &kListener, &manager);
    wl_display_roundtrip_queue(display, queue);
    if (manager) {
        wl_proxy_set_queue(manager, nullptr);
    }
    wl_registry_destroy(registry);
    wl_event_queue_destroy(queue);
    return manager;
}

}

void hold(QWindow* window)
{
    release();
    auto* app = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>() : nullptr;
    QPlatformNativeInterface* native = QGuiApplication::platformNativeInterface();
    if (!app || !native || !window || !app->display() || !app->seat()) {
        return;
    }
    auto* surface = static_cast<wl_surface*>(native->nativeResourceForWindow("surface", window));
    if (!surface) {
        return;
    }
    static wl_proxy* const manager = bindManager(app->display());
    if (!manager) {
        return;
    }
    g_inhibitor = wl_proxy_marshal_flags(manager, kInhibit, &kInhibitorInterface, 1, 0, nullptr, surface, app->seat());
    wl_display_flush(app->display());
}

void release()
{
    if (g_inhibitor) {
        wl_proxy_marshal_flags(g_inhibitor, kDestroy, nullptr, 1, WL_MARSHAL_FLAG_DESTROY);
        g_inhibitor = nullptr;
    }
}

}

#else

namespace fragman::shortcut_inhibitor {

void hold(QWindow*) {}
void release() {}

}

#endif
