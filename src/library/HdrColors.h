#pragma once

#include <QString>

namespace fragman::hdr {

// ffmpeg filter that turns HDR (PQ) video into the colours of an ordinary screen, as RGB.
// Empty when its colour table cannot be written.
QString toSdrFilter();
// The same as BT.709 video.
QString toSdrVideoFilter();

// Escapes a file name for use as an option inside a filter graph.
QString escapeFilterPath(const QString& path);

}
