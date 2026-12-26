#include "core/LayerShell.h"

#include <QGuiApplication>
#include <QScreen>
#include <QWindow>

#include <cstring>

#if defined(FRAGMAN_HAS_LAYERSHELLQT)
#include <LayerShellQt/Window>
#include <wayland-client.h>
#endif

namespace fragman::layer_shell {

bool available()
{
#if defined(FRAGMAN_HAS_LAYERSHELLQT)
    static const bool found = [] {
        if (!QGuiApplication::platformName().startsWith(QStringLiteral("wayland"), Qt::CaseInsensitive)) {
            return false;
        }
        wl_display* display = wl_display_connect(nullptr);
        if (!display) {
            return false;
        }
        static constexpr wl_registry_listener kListener{
            [](void* data, wl_registry*, uint32_t, const char* interface, uint32_t) {
                if (std::strcmp(interface, "zwlr_layer_shell_v1") == 0) {
                    *static_cast<bool*>(data) = true;
                }
            },
            [](void*, wl_registry*, uint32_t) {},
        };
        bool offered = false;
        wl_registry* registry = wl_display_get_registry(display);
        wl_registry_add_listener(registry, &kListener, &offered);
        wl_display_roundtrip(display);
        wl_registry_destroy(registry);
        wl_display_disconnect(display);
        return offered;
    }();
    return found;
#else
    return false;
#endif
}

bool cover(QWindow* window, QScreen* screen)
{
#if defined(FRAGMAN_HAS_LAYERSHELLQT)
    if (!window || !screen || !available()) {
        return false;
    }
    window->setScreen(screen);
    auto* layer = LayerShellQt::Window::get(window);
    if (!layer) {
        return false;
    }
    layer->setLayer(LayerShellQt::Window::LayerOverlay);
    layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityExclusive);
    layer->setExclusiveZone(-1);
    layer->setScope(QStringLiteral("fragman-screenshot"));
    LayerShellQt::Window::Anchors anchors = LayerShellQt::Window::AnchorTop;
    anchors |= LayerShellQt::Window::AnchorBottom;
    anchors |= LayerShellQt::Window::AnchorLeft;
    anchors |= LayerShellQt::Window::AnchorRight;
    layer->setAnchors(anchors);
    window->resize(screen->size());
    return true;
#else
    (void)window;
    (void)screen;
    return false;
#endif
}

}
