#include "editor/FrameTexture.h"

#include <QQuickWindow>
#include <QSGRendererInterface>

#ifdef FRAGMAN_HAS_RHI
#include <rhi/qrhi.h>
#endif

namespace fragman {

FrameTexture* FrameTexture::create(QQuickWindow* window)
{
#ifdef FRAGMAN_HAS_RHI
    if (window && QSGRendererInterface::isApiRhiBased(window->rendererInterface()->graphicsApi())) {
        return new FrameTexture;
    }
#else
    (void)window;
#endif
    return nullptr;
}

FrameTexture::~FrameTexture()
{
#ifdef FRAGMAN_HAS_RHI
    if (m_texture) {
        m_texture->deleteLater();
    }
#endif
}

void FrameTexture::setImage(const QImage& image)
{
    m_image = image;
    m_size = image.size();
}

qint64 FrameTexture::comparisonKey() const
{
    return static_cast<qint64>(reinterpret_cast<quintptr>(this));
}

QRhiTexture* FrameTexture::rhiTexture() const
{
    return m_texture;
}

QSize FrameTexture::textureSize() const
{
    return m_size;
}

void FrameTexture::commitTextureOperations(QRhi* rhi, QRhiResourceUpdateBatch* updates)
{
#ifdef FRAGMAN_HAS_RHI
    if (m_image.isNull()) {
        return;
    }
    if (!m_texture || m_texture->pixelSize() != m_size) {
        if (m_texture) {
            m_texture->deleteLater();
        }
        m_texture = rhi->newTexture(QRhiTexture::RGBA8, m_size);
        if (!m_texture->create()) {
            delete m_texture;
            m_texture = nullptr;
            return;
        }
    }
    updates->uploadTexture(m_texture, m_image);
    m_image = QImage();
#else
    (void)rhi;
    (void)updates;
#endif
}

}
