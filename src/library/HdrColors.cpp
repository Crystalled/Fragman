#include "library/HdrColors.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>
#include <array>
#include <cmath>

namespace fragman::hdr {

namespace {
constexpr int kTableSize = 33;
// White of the desktop on a usual HDR screen. Brighter light is squeezed into what is left above the knee.
constexpr double kWhiteNits = 250.0;
constexpr double kKnee = 0.8;

double pqToNits(double value)
{
    constexpr double m1 = 2610.0 / 16384.0;
    constexpr double m2 = 2523.0 / 32.0;
    constexpr double c1 = 3424.0 / 4096.0;
    constexpr double c2 = 2413.0 / 128.0;
    constexpr double c3 = 2392.0 / 128.0;
    const double p = std::pow(value, 1.0 / m2);
    return 10000.0 * std::pow(std::max(p - c1, 0.0) / (c2 - c3 * p), 1.0 / m1);
}

double toSrgb(double light)
{
    const double value = std::clamp(light, 0.0, 1.0);
    return value <= 0.0031308 ? 12.92 * value : 1.055 * std::pow(value, 1.0 / 2.4) - 0.055;
}

double squeeze(double light)
{
    return light <= kKnee ? light : kKnee + (1.0 - kKnee) * (1.0 - std::exp(-(light - kKnee) / (1.0 - kKnee)));
}

QByteArray colorTable()
{
    std::array<double, kTableSize> light{};
    for (int i = 0; i < kTableSize; ++i) {
        light[static_cast<std::size_t>(i)] = pqToNits(static_cast<double>(i) / (kTableSize - 1)) / kWhiteNits;
    }
    QByteArray table = "LUT_3D_SIZE " + QByteArray::number(kTableSize) + '\n';
    for (const double b : light) {
        for (const double g : light) {
            for (const double r : light) {
                // BT.2020 to BT.709
                const std::array<double, 3> rgb{
                    std::max(0.0, 1.660491 * r - 0.587641 * g - 0.072850 * b),
                    std::max(0.0, -0.124550 * r + 1.132900 * g - 0.008349 * b),
                    std::max(0.0, -0.018151 * r - 0.100579 * g + 1.118730 * b)};
                const double brightest = *std::max_element(rgb.begin(), rgb.end());
                const double scale = brightest > 0.0 ? squeeze(brightest) / brightest : 1.0;
                table += QByteArray::number(toSrgb(rgb[0] * scale), 'f', 5) + ' ' +
                    QByteArray::number(toSrgb(rgb[1] * scale), 'f', 5) + ' ' +
                    QByteArray::number(toSrgb(rgb[2] * scale), 'f', 5) + '\n';
            }
        }
    }
    return table;
}

QString tableFile()
{
    static QMutex mutex;
    const QMutexLocker lock(&mutex);
    const QDir dir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation));
    const QString path = dir.filePath(QStringLiteral("hdr-to-sdr-1.cube"));
    if (QFile::exists(path)) {
        return path;
    }
    QSaveFile file(path);
    if (!dir.mkpath(QStringLiteral(".")) || !file.open(QIODevice::WriteOnly)) {
        return {};
    }
    file.write(colorTable());
    return file.commit() ? path : QString();
}
}

QString escapeFilterPath(const QString& path)
{
    // Once for the option and once for the graph around it.
    QString escaped = path;
    for (const QString& special : {QStringLiteral("\\':"), QStringLiteral("\\'[],;")}) {
        QString next;
        for (const QChar c : std::as_const(escaped)) {
            if (special.contains(c)) {
                next += QLatin1Char('\\');
            }
            next += c;
        }
        escaped = next;
    }
    return escaped;
}

QString toSdrFilter()
{
    const QString table = tableFile();
    if (table.isEmpty()) {
        return {};
    }
    return QStringLiteral("scale,format=gbrp10le,lut3d=file=%1,"
                          "setparams=color_primaries=bt709:color_trc=bt709:colorspace=gbr").arg(escapeFilterPath(table));
}

QString toSdrVideoFilter()
{
    const QString filter = toSdrFilter();
    return filter.isEmpty() ? filter
                            : filter + QStringLiteral(",scale=out_color_matrix=bt709:out_range=tv,format=yuv420p");
}

}
