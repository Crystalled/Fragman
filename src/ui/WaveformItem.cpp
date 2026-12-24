#include "ui/WaveformItem.h"

#include <QSGGeometryNode>
#include <QSGVertexColorMaterial>

#include <algorithm>
#include <cmath>

namespace clipstudio {

WaveformItem::WaveformItem(QQuickItem* parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents, true);
}

void WaveformItem::refresh()
{
    update();
    emit changed();
}

void WaveformItem::setLevels(const QList<qreal>& levels)
{
    if (m_levels != levels) {
        m_levels = levels;
        refresh();
    }
}

void WaveformItem::setColor(const QColor& color)
{
    if (m_color != color) {
        m_color = color;
        refresh();
    }
}

void WaveformItem::setRangeColor(const QColor& color)
{
    if (m_rangeColor != color) {
        m_rangeColor = color;
        refresh();
    }
}

void WaveformItem::setRangeStart(qreal value)
{
    if (m_rangeStart != value) {
        m_rangeStart = value;
        refresh();
    }
}

void WaveformItem::setRangeEnd(qreal value)
{
    if (m_rangeEnd != value) {
        m_rangeEnd = value;
        refresh();
    }
}

void WaveformItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        update();
    }
}

QSGNode* WaveformItem::updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData*)
{
    constexpr qreal kPitch = 5.0;
    constexpr qreal kBarWidth = 3.0;
    const int bars = static_cast<int>(std::floor((width() + kPitch - kBarWidth) / kPitch));
    if (bars < 1 || height() < 2.0) {
        delete oldNode;
        return nullptr;
    }

    auto* node = static_cast<QSGGeometryNode*>(oldNode);
    if (!node) {
        node = new QSGGeometryNode;
        auto* geometry = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), 0);
        geometry->setDrawingMode(QSGGeometry::DrawTriangles);
        node->setGeometry(geometry);
        node->setFlag(QSGNode::OwnsGeometry);
        node->setMaterial(new QSGVertexColorMaterial);
        node->setFlag(QSGNode::OwnsMaterial);
    }

    QSGGeometry* geometry = node->geometry();
    if (geometry->vertexCount() != bars * 6) {
        geometry->allocate(bars * 6);
    }
    auto* vertex = geometry->vertexDataAsColoredPoint2D();
    const qreal pitch = bars > 1 ? (width() - kBarWidth) / (bars - 1) : 0.0;
    for (int i = 0; i < bars; ++i) {
        qreal level = 0.0;
        if (!m_levels.isEmpty()) {
            const qsizetype from = i * m_levels.size() / bars;
            const qsizetype to = std::min(m_levels.size(), std::max(from + 1, (i + 1) * m_levels.size() / bars));
            level = *std::max_element(m_levels.cbegin() + from, m_levels.cbegin() + to);
        }
        const qreal barHeight = std::max(2.0, std::round(level * height()));
        const auto left = static_cast<float>(std::round(i * pitch));
        const auto right = static_cast<float>(left + kBarWidth);
        const auto top = static_cast<float>(std::round((height() - barHeight) / 2));
        const auto bottom = static_cast<float>(top + barHeight);
        const qreal center = (i + 0.5) / bars;
        const QColor& c = (center >= m_rangeStart && center <= m_rangeEnd) ? m_rangeColor : m_color;
        const auto channel = [&c](int value) { return static_cast<uchar>(value * c.alpha() / 255); };
        const uchar r = channel(c.red());
        const uchar g = channel(c.green());
        const uchar b = channel(c.blue());
        const auto a = static_cast<uchar>(c.alpha());
        const auto put = [&](float x, float y) { (vertex++)->set(x, y, r, g, b, a); };
        put(left, top);
        put(right, top);
        put(left, bottom);
        put(left, bottom);
        put(right, top);
        put(right, bottom);
    }
    node->markDirty(QSGNode::DirtyGeometry);
    return node;
}

}
