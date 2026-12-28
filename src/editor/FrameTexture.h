#pragma once

#include <QImage>
#include <QSGTexture>

class QQuickWindow;
class QRhiTexture;

namespace fragman {

// Takes one picture after another without a new texture for each.
class FrameTexture : public QSGTexture {
public:
    // Null where Qt Quick draws in software, which has no such textures.
    static FrameTexture* create(QQuickWindow* window);
    ~FrameTexture() override;

    // Red, green, blue and a filler or an alpha of 255, eight bits each.
    void setImage(const QImage& image);

    qint64 comparisonKey() const override;
    QRhiTexture* rhiTexture() const override;
    QSize textureSize() const override;
    bool hasAlphaChannel() const override { return false; }
    bool hasMipmaps() const override { return false; }
    void commitTextureOperations(QRhi* rhi, QRhiResourceUpdateBatch* updates) override;

private:
    FrameTexture() = default;

    QImage m_image;
    QSize m_size;
    QRhiTexture* m_texture = nullptr;
};

}
