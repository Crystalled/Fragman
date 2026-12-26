#include "capture/WaylandOutputs.h"

#if defined(FRAGMAN_HAS_WAYLAND_CLIENT)

#include <wayland-client.h>

#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace fragman::wayland_outputs {

namespace {

struct Output {
    wl_output* handle = nullptr;
    QString name;
    QSize mode;
    bool turned = false;
};

using Outputs = std::vector<std::unique_ptr<Output>>;

constexpr wl_output_listener kOutputListener{
    [](void* data, wl_output*, std::int32_t, std::int32_t, std::int32_t, std::int32_t, std::int32_t,
       const char*, const char*, std::int32_t transform) {
        static_cast<Output*>(data)->turned = transform % 2 != 0;
    },
    [](void* data, wl_output*, std::uint32_t flags, std::int32_t width, std::int32_t height, std::int32_t) {
        if (flags & WL_OUTPUT_MODE_CURRENT) {
            static_cast<Output*>(data)->mode = QSize(width, height);
        }
    },
    [](void*, wl_output*) {},
    [](void*, wl_output*, std::int32_t) {},
    [](void* data, wl_output*, const char* name) { static_cast<Output*>(data)->name = QString::fromUtf8(name); },
    [](void*, wl_output*, const char*) {},
};

constexpr wl_registry_listener kRegistryListener{
    [](void* data, wl_registry* registry, std::uint32_t id, const char* interface, std::uint32_t version) {
        if (std::strcmp(interface, wl_output_interface.name) != 0 || version < WL_OUTPUT_NAME_SINCE_VERSION) {
            return;
        }
        auto output = std::make_unique<Output>();
        output->handle = static_cast<wl_output*>(
            wl_registry_bind(registry, id, &wl_output_interface, WL_OUTPUT_NAME_SINCE_VERSION));
        wl_output_add_listener(output->handle, &kOutputListener, output.get());
        static_cast<Outputs*>(data)->push_back(std::move(output));
    },
    [](void*, wl_registry*, std::uint32_t) {},
};

}

QSize pixelSize(const QString& screenName)
{
    wl_display* display = wl_display_connect(nullptr);
    if (!display) {
        return {};
    }
    Outputs outputs;
    wl_registry* registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &kRegistryListener, &outputs);
    wl_display_roundtrip(display);
    wl_display_roundtrip(display);

    QSize size;
    for (const auto& output : outputs) {
        if (output->name == screenName && !output->mode.isEmpty()) {
            size = output->turned ? output->mode.transposed() : output->mode;
        }
        wl_output_destroy(output->handle);
    }
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return size;
}

}

#else

namespace fragman::wayland_outputs {

QSize pixelSize(const QString&)
{
    return {};
}

}

#endif
