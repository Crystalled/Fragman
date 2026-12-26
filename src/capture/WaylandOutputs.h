#pragma once

#include <QSize>
#include <QString>

namespace fragman::wayland_outputs {

// Real pixels of the screen. With 125% scaling Qt only knows the rounded-up factor 2.
QSize pixelSize(const QString& screenName);

}
