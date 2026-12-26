#include "capture/Markup.h"

#include <QImage>
#include <QPainter>
#include <QPolygonF>
#include <QVariantMap>

#include <algorithm>
#include <cmath>

namespace fragman::markup {

void paint(QImage& image, const QVariantList& strokes)
{
    image.convertTo(QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(1.0);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal penWidth = std::max(2.0, image.width() * 0.0035);
    for (const QVariant& entry : strokes) {
        const QVariantMap stroke = entry.toMap();
        QPolygonF points;
        for (const QVariant& value : stroke.value(QStringLiteral("points")).toList()) {
            const QVariantMap point = value.toMap();
            points.append(QPointF(point.value(QStringLiteral("x")).toReal() * image.width(),
                                  point.value(QStringLiteral("y")).toReal() * image.height()));
        }
        if (points.size() < 2) {
            continue;
        }
        const QColor color(stroke.value(QStringLiteral("color")).toString());
        const QRectF area = QRectF(points.first(), points.last()).normalized();
        painter.setPen(QPen(color, penWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const QString tool = stroke.value(QStringLiteral("tool")).toString();
        if (tool == QStringLiteral("box")) {
            painter.drawRect(area);
        } else if (tool == QStringLiteral("fill")) {
            painter.fillRect(area, color);
        } else if (tool == QStringLiteral("circle")) {
            painter.drawEllipse(area);
        } else if (tool == QStringLiteral("arrow")) {
            const QPointF tip = points.last();
            const qreal angle = std::atan2(tip.y() - points.first().y(), tip.x() - points.first().x());
            const qreal head = penWidth * 5.0;
            painter.drawLine(points.first(), tip);
            for (const qreal turn : {-0.5, 0.5}) {
                painter.drawLine(tip, tip - QPointF(head * std::cos(angle + turn), head * std::sin(angle + turn)));
            }
        } else {
            painter.drawPolyline(points);
        }
    }
}

}
