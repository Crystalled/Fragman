#pragma once

#include <QColor>
#include <QList>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

namespace clipstudio {

class WaveformItem : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QList<qreal> levels MEMBER m_levels WRITE setLevels NOTIFY changed)
    Q_PROPERTY(QColor color MEMBER m_color WRITE setColor NOTIFY changed)
    Q_PROPERTY(QColor rangeColor MEMBER m_rangeColor WRITE setRangeColor NOTIFY changed)
    Q_PROPERTY(qreal rangeStart MEMBER m_rangeStart WRITE setRangeStart NOTIFY changed)
    Q_PROPERTY(qreal rangeEnd MEMBER m_rangeEnd WRITE setRangeEnd NOTIFY changed)

public:
    explicit WaveformItem(QQuickItem* parent = nullptr);

    void setLevels(const QList<qreal>& levels);
    void setColor(const QColor& color);
    void setRangeColor(const QColor& color);
    void setRangeStart(qreal value);
    void setRangeEnd(qreal value);

signals:
    void changed();

protected:
    QSGNode* updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData*) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    void refresh();

    QList<qreal> m_levels;
    QColor m_color{255, 255, 255, 102};
    QColor m_rangeColor{255, 216, 74};
    qreal m_rangeStart = 0.0;
    qreal m_rangeEnd = 0.0;
};

}
