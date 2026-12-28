#pragma once

#include <QHash>
#include <QSize>
#include <QString>

namespace fragman::wayland_outputs {

// Real pixels of every screen, by name. With 125% scaling Qt only knows the rounded-up factor 2.
QHash<QString, QSize> pixelSizes();

}
