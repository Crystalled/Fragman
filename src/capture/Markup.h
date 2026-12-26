#pragma once

#include <QVariantList>

class QImage;

namespace fragman::markup {

// Draws what MarkupLayer.qml collected, with points between 0 and 1.
void paint(QImage& image, const QVariantList& strokes);

}
