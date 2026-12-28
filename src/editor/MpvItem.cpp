#include "editor/MpvItem.h"

#include "editor/FrameTexture.h"
#include "editor/ScrubFrames.h"
#include "library/HdrColors.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QQuickWindow>
#include <QSGSimpleTextureNode>
#include <QSGTexture>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>

#include <algorithm>
#include <clocale>
#include <cmath>
#include <cstring>
#include <mutex>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objbase.h>
#endif

#ifdef FRAGMAN_HAS_LIBMPV
#include <mpv/client.h>
#include <mpv/render.h>
#endif

namespace fragman {

namespace {

#ifdef _WIN32
void retainWindowsMtaForQtWinRtCache()
{
    static std::once_flag once;
    static CO_MTA_USAGE_COOKIE mtaCookie = nullptr;
    std::call_once(once, []() {
        CoIncrementMTAUsage(&mtaCookie);
    });
}
#endif

#ifdef FRAGMAN_HAS_LIBMPV
QStringList extractMp4TrackNames(const QString& localPath)
{
    QStringList names;
    if (!localPath.endsWith(QStringLiteral(".mp4"), Qt::CaseInsensitive) &&
        !localPath.endsWith(QStringLiteral(".m4v"), Qt::CaseInsensitive) &&
        !localPath.endsWith(QStringLiteral(".mov"), Qt::CaseInsensitive)) {
        return names;
    }

    QFile f(localPath);
    if (!f.open(QIODevice::ReadOnly)) {
        return names;
    }

    auto scanChunk = [&](const QByteArray& buf) {
        static const QByteArray kUdta("udta", 4);
        static const QByteArray kName("name", 4);
        qsizetype pos = 0;
        while ((pos = buf.indexOf(kUdta, pos)) >= 0) {
            if (pos + 12 <= buf.size() && buf.mid(pos + 8, 4) == kName) {
                const auto* b = reinterpret_cast<const unsigned char*>(buf.constData() + pos + 4);
                const quint32 boxSize =
                    (static_cast<quint32>(b[0]) << 24) |
                    (static_cast<quint32>(b[1]) << 16) |
                    (static_cast<quint32>(b[2]) << 8) |
                    static_cast<quint32>(b[3]);
                if (boxSize > 8 && boxSize <= 128 && pos + 4 + static_cast<qsizetype>(boxSize) <= buf.size()) {
                    const QString parsed = QString::fromUtf8(
                        buf.constData() + pos + 12,
                        static_cast<qsizetype>(boxSize - 8)).trimmed();
                    if (!parsed.isEmpty()) {
                        names.append(parsed);
                    }
                }
            }
            pos += 4;
        }
    };

    const qint64 fileSize = f.size();
    const qint64 headLen = std::min<qint64>(fileSize, 131072);
    scanChunk(f.read(headLen));
    if (names.isEmpty() && fileSize > headLen) {
        const qint64 tailStart = std::max<qint64>(headLen, fileSize - 262144);
        if (f.seek(tailStart)) {
            scanChunk(f.read(fileSize - tailStart));
        }
    }
    return names;
}

QString nodeString(const mpv_node* node)
{
    if (!node || node->format != MPV_FORMAT_STRING || !node->u.string) {
        return {};
    }
    return QString::fromUtf8(node->u.string);
}

int nodeInt(const mpv_node* node, int fallback = 0)
{
    if (!node) {
        return fallback;
    }
    if (node->format == MPV_FORMAT_INT64) {
        return static_cast<int>(node->u.int64);
    }
    if (node->format == MPV_FORMAT_DOUBLE) {
        return static_cast<int>(node->u.double_);
    }
    return fallback;
}
#endif

}

MpvItem::MpvItem(QQuickItem* parent)
    : QQuickItem(parent)
    , m_scrubFrames(new ScrubFrames(this))
    , m_scrubRest(new QTimer(this))
    , m_scrubGuard(new QTimer(this))
    , m_audioMixTimer(new QTimer(this))
    , m_trimClampTimer(new QTimer(this))
{
    // A seek that reports nothing back must not hold up the ones after it.
    m_scrubGuard->setSingleShot(true);
    m_scrubGuard->setInterval(700);
    connect(m_scrubGuard, &QTimer::timeout, this, &MpvItem::scrubArrived);
    m_scrubRest->setSingleShot(true);
    m_scrubRest->setInterval(90);
    connect(m_scrubRest, &QTimer::timeout, this, [this]() {
        if (!m_scrubInFlight && m_nextScrub) {
            sendScrub(*std::exchange(m_nextScrub, std::nullopt));
        }
    });
    setFlag(ItemHasContents, true);
    setClip(true);
    m_audioMixTimer->setSingleShot(true);
    m_audioMixTimer->setInterval(55);
    connect(m_audioMixTimer, &QTimer::timeout, this, [this]() {
        if (!m_destroying.load()) {
            applyAudioMixing();
        }
    });
    m_trimClampTimer->setSingleShot(true);
    m_trimClampTimer->setInterval(35);
    connect(m_trimClampTimer, &QTimer::timeout, this, [this]() {
        if (!m_destroying.load()) {
            applyTrimClampNow();
        }
    });
    initMpv();
}

MpvItem::~MpvItem()
{
    m_scrubDecoder.waitForDone();
    destroyMpv();
}

void MpvItem::initMpv()
{
#ifdef _WIN32
    retainWindowsMtaForQtWinRtCache();
#endif
#ifdef FRAGMAN_HAS_LIBMPV
    // mpv refuses anything else. main() has set it by now, other threads may be reading it.
    if (const char* current = std::setlocale(LC_NUMERIC, nullptr); !current || std::strcmp(current, "C") != 0) {
        std::setlocale(LC_NUMERIC, "C");
    }
    m_mpv = mpv_create();
    if (!m_mpv) {
        return;
    }

    mpv_set_option_string(m_mpv, "vo", "libmpv");
    mpv_set_option_string(m_mpv, "keep-open", "yes");
    mpv_set_option_string(m_mpv, "ytdl", "no");
    mpv_set_option_string(m_mpv, "hwdec", m_hwdecDisabled ? "no" : "auto-copy-safe");
    mpv_set_option_string(m_mpv, "audio-display", "no");
    mpv_set_option_string(m_mpv, "idle", "yes");
    mpv_set_option_string(m_mpv, "demuxer-max-bytes", "12MiB");
    mpv_set_option_string(m_mpv, "demuxer-max-back-bytes", "6MiB");
    mpv_set_option_string(m_mpv, "start", "0");
    mpv_set_option_string(m_mpv, "cache", "no");
    mpv_set_option_string(m_mpv, "config", "no");
    mpv_set_option_string(m_mpv, "audio-client-name", "Fragman");
    mpv_set_option_string(m_mpv, "load-scripts", "no");
    mpv_set_option_string(m_mpv, "sws-scaler", "fast-bilinear");
    mpv_set_option_string(m_mpv, "sws-fast", "yes");
    mpv_set_option_string(m_mpv, "sws-allow-zimg", "no");
    mpv_set_option_string(m_mpv, "video-zoom", "0");
    mpv_set_option_string(m_mpv, "video-pan-x", "0");
    mpv_set_option_string(m_mpv, "video-pan-y", "0");

    if (qEnvironmentVariable("QT_QPA_PLATFORM") == QStringLiteral("offscreen")) {
        mpv_set_option_string(m_mpv, "ao", "null");
    }

    if (mpv_initialize(m_mpv) < 0) {
        mpv_terminate_destroy(m_mpv);
        m_mpv = nullptr;
        return;
    }

    mpv_observe_property(m_mpv, 0, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(m_mpv, 0, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(m_mpv, 0, "duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(m_mpv, 0, "volume", MPV_FORMAT_DOUBLE);
    mpv_observe_property(m_mpv, 0, "mute", MPV_FORMAT_FLAG);
    mpv_observe_property(m_mpv, 0, "track-list", MPV_FORMAT_NODE);
    mpv_observe_property(m_mpv, 0, "eof-reached", MPV_FORMAT_FLAG);
    mpv_observe_property(m_mpv, 0, "video-out-params", MPV_FORMAT_NODE);
    mpv_observe_property(m_mpv, 0, "video-params/gamma", MPV_FORMAT_STRING);

    mpv_set_wakeup_callback(m_mpv, &MpvItem::onMpvEvents, this);

    char apiType[] = MPV_RENDER_API_TYPE_SW;
    mpv_render_param params[]{
        {MPV_RENDER_PARAM_API_TYPE, apiType},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };

    if (mpv_render_context_create(&m_renderCtx, m_mpv, params) < 0) {
        mpv_set_wakeup_callback(m_mpv, nullptr, nullptr);
        mpv_terminate_destroy(m_mpv);
        m_mpv = nullptr;
        return;
    }

    mpv_render_context_set_update_callback(m_renderCtx, &MpvItem::onMpvUpdate, this);
    m_available = true;
#else
    m_available = false;
#endif
}

void MpvItem::destroyMpv()
{
    m_destroying.store(true);
    if (m_audioMixTimer) {
        m_audioMixTimer->stop();
    }
    if (m_trimClampTimer) {
        m_trimClampTimer->stop();
    }
#ifdef FRAGMAN_HAS_LIBMPV
    if (m_renderCtx) {
        mpv_render_context_set_update_callback(m_renderCtx, nullptr, nullptr);
    }
    if (m_mpv) {
        mpv_set_wakeup_callback(m_mpv, nullptr, nullptr);
        const char* stopCmd[] = {"stop", nullptr};
        mpv_command_async(m_mpv, 0, stopCmd);
    }
    if (m_renderCtx) {
        mpv_render_context_free(m_renderCtx);
        m_renderCtx = nullptr;
    }
    if (m_mpv) {
        mpv_terminate_destroy(m_mpv);
        m_mpv = nullptr;
    }
#endif
    m_swBuffer = QImage();
}

void MpvItem::onMpvEvents(void* ctx)
{
    auto* self = static_cast<MpvItem*>(ctx);
    if (!self || self->m_destroying.load()) {
        return;
    }
    if (!self->m_eventsPending.exchange(true)) {
        QMetaObject::invokeMethod(self, &MpvItem::processMpvEvents, Qt::QueuedConnection);
    }
}

void MpvItem::onMpvUpdate(void* ctx)
{
    auto* self = static_cast<MpvItem*>(ctx);
    if (!self || self->m_destroying.load()) {
        return;
    }
    self->m_frameDirty.store(true);
    if (!self->m_updatePending.exchange(true)) {
        QMetaObject::invokeMethod(self, &MpvItem::requestFrameUpdate, Qt::QueuedConnection);
    }
}

void MpvItem::requestFrameUpdate()
{
    m_updatePending.store(false);
    if (!m_destroying.load()) {
        update();
    }
}

void MpvItem::processMpvEvents()
{
    m_eventsPending.store(false);
#ifdef FRAGMAN_HAS_LIBMPV
    if (!m_mpv || m_destroying.load()) {
        return;
    }

    while (true) {
        mpv_event* ev = mpv_wait_event(m_mpv, 0);
        if (!ev || ev->event_id == MPV_EVENT_NONE) {
            break;
        }
        switch (ev->event_id) {
        case MPV_EVENT_FILE_LOADED:
            if (!m_stopped) {
                mpv_get_property_async(m_mpv, m_loadRound, "track-list", MPV_FORMAT_NODE);
            }
            break;
        case MPV_EVENT_GET_PROPERTY_REPLY: {
            const auto* prop = static_cast<mpv_event_property*>(ev->data);
            if (ev->reply_userdata != m_loadRound || m_stopped) {
                break;
            }
            if (ev->error >= 0 && prop && prop->format == MPV_FORMAT_NODE) {
                readTracks(static_cast<mpv_node*>(prop->data));
            }
            fileLoaded();
            break;
        }
        case MPV_EVENT_PLAYBACK_RESTART: {
            scrubArrived();
            if (m_postLoadRestartPending && m_loaded) {
                const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
                if (m_playing || nowMs > m_postLoadGuardUntilMs || m_postLoadSnapCount >= 4) {
                    m_postLoadRestartPending = false;
                    m_postLoadGuardUntilMs = 0;
                } else {
                    const double targetStart = (hasEffectiveTrimRange() && m_trimStartSec > 0.0) ? m_trimStartSec : 0.0;
                    if (m_position > targetStart + 0.30) {
                        ++m_postLoadSnapCount;
                        seekExact(targetStart);
                    }
                }
            }
            update();
            break;
        }
        case MPV_EVENT_END_FILE: {
            const auto* endEv = static_cast<mpv_event_end_file*>(ev->data);
            if (endEv && endEv->reason == MPV_END_FILE_REASON_ERROR) {
                emit playbackError(QString::fromUtf8(mpv_error_string(endEv->error)));
            }
            break;
        }
        case MPV_EVENT_PROPERTY_CHANGE: {
            const auto* prop = static_cast<mpv_event_property*>(ev->data);
            if (prop && prop->name) {
                handlePropertyChange(prop->name, static_cast<int>(prop->format), prop->data);
            }
            break;
        }
        default:
            break;
        }
    }
#endif
}

void MpvItem::fileLoaded()
{
    m_loaded = true;
    emit loadedChanged();
    applyAudioMixing(false);
    if (m_initialLoadResetPending) {
        m_initialLoadResetPending = false;
        const double targetStart = (hasEffectiveTrimRange() && m_trimStartSec > 0.0) ? m_trimStartSec : 0.0;
        if (m_audioTracks.size() >= 2) {
            m_postLoadRestartPending = true;
            m_postLoadGuardUntilMs = QDateTime::currentMSecsSinceEpoch() + 1200;
            m_postLoadSnapCount = 0;
        }
        seekExact(targetStart);
    }
    update();
}

void MpvItem::setMpvText(const char* name, const QByteArray& value)
{
#ifdef FRAGMAN_HAS_LIBMPV
    if (m_mpv) {
        const char* text = value.constData();
        mpv_set_property_async(m_mpv, 0, name, MPV_FORMAT_STRING, &text);
    }
#else
    (void)name;
    (void)value;
#endif
}

void MpvItem::setPaused(bool paused)
{
#ifdef FRAGMAN_HAS_LIBMPV
    if (m_mpv) {
        int flag = paused ? 1 : 0;
        mpv_set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &flag);
    }
#else
    (void)paused;
#endif
}

void MpvItem::readVideoSize(const mpv_node* node)
{
#ifdef FRAGMAN_HAS_LIBMPV
    if (!node || node->format != MPV_FORMAT_NODE_MAP || !node->u.list) {
        return;
    }
    QSize size;
    int rotation = 0;
    for (int i = 0; i < node->u.list->num; ++i) {
        const char* key = node->u.list->keys[i];
        const int value = nodeInt(&node->u.list->values[i]);
        if (std::strcmp(key, "dw") == 0) size.setWidth(value);
        else if (std::strcmp(key, "dh") == 0) size.setHeight(value);
        else if (std::strcmp(key, "rotate") == 0) rotation = value;
    }
    if (rotation % 180 == 90) {
        size.transpose();
    }
    if (!size.isEmpty() && m_videoSize != size) {
        m_videoSize = size;
        m_frameDirty.store(true);
        update();
    }
#else
    (void)node;
#endif
}

void MpvItem::handlePropertyChange(const char* name, int format, void* data)
{
#ifdef FRAGMAN_HAS_LIBMPV
    if (!name) {
        return;
    }
    if (std::strcmp(name, "video-params/gamma") == 0) {
        // The picture is drawn in software, where mpv does not convert HDR itself.
        const char* gamma = format == MPV_FORMAT_STRING && data ? *static_cast<char**>(data) : nullptr;
        const bool isHdr = gamma && std::strcmp(gamma, "pq") == 0;
        m_gamma = gamma;
        if (gamma && isHdr != m_hdrFilter) {
            const QByteArray graph = isHdr ? hdr::toSdrVideoFilter().toUtf8() : QByteArray();
            const QByteArray filter = graph.isEmpty()
                ? graph
                : "lavfi=graph=%" + QByteArray::number(graph.size()) + '%' + graph;
            setMpvText("vf", filter);
            m_hdrFilter = isHdr;
        }
    } else if (std::strcmp(name, "video-out-params") == 0) {
        readVideoSize(format == MPV_FORMAT_NODE ? static_cast<mpv_node*>(data) : nullptr);
    } else if (std::strcmp(name, "pause") == 0 && format == MPV_FORMAT_FLAG && data) {
        const bool nowPlaying = (*static_cast<int*>(data) == 0);
        if (nowPlaying) {
            m_postLoadRestartPending = false;
            m_postLoadGuardUntilMs = 0;
        }
        if (m_playing != nowPlaying) {
            m_playing = nowPlaying;
            emit playingChanged();
        }
    } else if (std::strcmp(name, "time-pos") == 0 && format == MPV_FORMAT_DOUBLE && data) {
        const double pos = *static_cast<double*>(data);
        if (m_postLoadRestartPending && m_loaded) {
            const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
            if (m_playing || nowMs > m_postLoadGuardUntilMs || m_postLoadSnapCount >= 4) {
                m_postLoadRestartPending = false;
                m_postLoadGuardUntilMs = 0;
            } else {
                const double targetStart = (hasEffectiveTrimRange() && m_trimStartSec > 0.0) ? m_trimStartSec : 0.0;
                if (pos > targetStart + 0.30) {
                    ++m_postLoadSnapCount;
                    seekExact(targetStart);
                    return;
                }
            }
        }
        if (std::abs(m_position - pos) >= 0.01) {
            m_position = pos;
            emit positionChanged();
        }
        if (m_playing && hasEffectiveTrimRange()) {
            const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
            if ((nowMs - m_lastTrimLoopSeekMs) >= 180 &&
                (m_position >= m_trimEndSec - 0.04 || m_position < m_trimStartSec - 0.25)) {
                m_lastTrimLoopSeekMs = nowMs;
                m_eofReached = false;
                seek(m_trimStartSec);
            }
        }
    } else if (std::strcmp(name, "duration") == 0 && format == MPV_FORMAT_DOUBLE && data) {
        const double dur = *static_cast<double*>(data);
        if (std::abs(m_duration - dur) >= 0.01) {
            m_duration = dur;
            emit durationChanged();
        }
    } else if (std::strcmp(name, "volume") == 0 && format == MPV_FORMAT_DOUBLE && data) {
        const double vol = *static_cast<double*>(data);
        if (std::abs(m_volume - vol) >= 0.1) {
            m_volume = vol;
            emit volumeChanged();
        }
    } else if (std::strcmp(name, "mute") == 0 && format == MPV_FORMAT_FLAG && data) {
        const bool m = (*static_cast<int*>(data) != 0);
        if (m_muted != m) {
            m_muted = m;
            emit mutedChanged();
        }
    } else if (std::strcmp(name, "track-list") == 0) {
        if (m_loaded && format == MPV_FORMAT_NODE) {
            readTracks(static_cast<mpv_node*>(data));
        }
    } else if (std::strcmp(name, "eof-reached") == 0 && format == MPV_FORMAT_FLAG && data) {
        const bool eof = (*static_cast<int*>(data) != 0);
        m_eofReached = eof;
        if (eof && m_playing) {
            if (hasEffectiveTrimRange()) {
                m_lastTrimLoopSeekMs = QDateTime::currentMSecsSinceEpoch();
                seekExact(m_trimStartSec);
                setPaused(false);
            } else {
                m_playing = false;
                emit playingChanged();
            }
        }
    }
#else
    (void)name;
    (void)format;
    (void)data;
#endif
}

void MpvItem::readTracks(const mpv_node* node)
{
#ifdef FRAGMAN_HAS_LIBMPV
    if (!node) {
        return;
    }

    QList<AudioTrackEntry> nextTracks;
    if (node->format == MPV_FORMAT_NODE_ARRAY && node->u.list) {
        for (int i = 0; i < node->u.list->num; ++i) {
            const mpv_node& item = node->u.list->values[i];
            if (item.format != MPV_FORMAT_NODE_MAP || !item.u.list) {
                continue;
            }
            const mpv_node* typeNode = nullptr;
            const mpv_node* idNode = nullptr;
            const mpv_node* titleNode = nullptr;
            const mpv_node* langNode = nullptr;
            const mpv_node* codecNode = nullptr;
            const mpv_node* chNode = nullptr;
            const mpv_node* selNode = nullptr;

            for (int k = 0; k < item.u.list->num; ++k) {
                const char* key = item.u.list->keys[k];
                const mpv_node* val = &item.u.list->values[k];
                if (std::strcmp(key, "type") == 0) typeNode = val;
                else if (std::strcmp(key, "id") == 0) idNode = val;
                else if (std::strcmp(key, "title") == 0) titleNode = val;
                else if (std::strcmp(key, "lang") == 0) langNode = val;
                else if (std::strcmp(key, "codec") == 0) codecNode = val;
                else if (std::strcmp(key, "demux-channel-count") == 0) chNode = val;
                else if (std::strcmp(key, "selected") == 0) selNode = val;
            }

            if (nodeString(typeNode) != QStringLiteral("audio")) {
                continue;
            }

            AudioTrackEntry entry;
            entry.id = nodeInt(idNode, 1);
            entry.title = nodeString(titleNode);
            entry.lang = nodeString(langNode);
            entry.codec = nodeString(codecNode);
            entry.channels = nodeInt(chNode, 2);
            entry.enabled = true;
            entry.gainDb = 0.0;
            (void)selNode;

            for (const AudioTrackEntry& prev : m_audioTracks) {
                if (prev.id == entry.id) {
                    entry.enabled = prev.enabled;
                    entry.gainDb = prev.gainDb;
                    break;
                }
            }
            nextTracks.append(entry);
        }
    }
    bool anyMissingTitle = false;
    for (const AudioTrackEntry& e : nextTracks) {
        if (e.title.isEmpty()) {
            anyMissingTitle = true;
            break;
        }
    }
    if (anyMissingTitle && m_source.isLocalFile()) {
        if (m_trackNamesOf != m_source) {
            m_trackNames = extractMp4TrackNames(m_source.toLocalFile());
            m_trackNamesOf = m_source;
        }
        if (m_trackNames.size() == nextTracks.size()) {
            for (int i = 0; i < nextTracks.size(); ++i) {
                if (nextTracks[i].title.isEmpty()) {
                    nextTracks[i].title = m_trackNames.at(i);
                }
            }
        }
    }

    if (nextTracks.size() >= 3 &&
        nextTracks.first().title.compare(QStringLiteral("All Audio"), Qt::CaseInsensitive) == 0) {
        nextTracks.removeFirst();
    }

    m_audioTracks = std::move(nextTracks);
    emit audioTracksChanged();
#else
    (void)node;
#endif
}

QString MpvItem::buildAudioMixFilter(const QList<AudioTrackEntry>& tracks)
{
    if (tracks.size() < 2) {
        return {};
    }

    QStringList parts;
    QStringList mixInputs;
    for (int i = 0; i < tracks.size(); ++i) {
        const AudioTrackEntry& t = tracks.at(i);
        const QString outPad = QStringLiteral("[a%1]").arg(i);
        if (!t.enabled) {
            parts.append(QStringLiteral("[aid%1]volume=0%2").arg(t.id).arg(outPad));
        } else {
            const double clampedDb = std::clamp(t.gainDb, -24.0, 12.0);
            parts.append(QStringLiteral("[aid%1]volume=%2dB%3")
                             .arg(t.id)
                             .arg(clampedDb, 0, 'f', 1)
                             .arg(outPad));
        }
        mixInputs.append(outPad);
    }

    parts.append(QStringLiteral("%1amix=inputs=%2:duration=longest:normalize=0[ao]")
                     .arg(mixInputs.join(QString()))
                     .arg(tracks.size()));
    return parts.join(QLatin1Char(';'));
}

void MpvItem::applyAudioMixing(bool restorePosition)
{
#ifdef FRAGMAN_HAS_LIBMPV
    if (!m_mpv || m_audioTracks.isEmpty()) {
        return;
    }

    if (m_audioTracks.size() == 1) {
        const AudioTrackEntry& t = m_audioTracks.first();
        setMpvText("lavfi-complex", "");
        setMpvText("aid", QByteArray::number(t.id));
        const double clampedDb = std::clamp(t.gainDb, -24.0, 12.0);
        if (!t.enabled) {
            setMpvText("af", "volume=0");
        } else if (std::abs(clampedDb) >= 0.05) {
            setMpvText("af", QStringLiteral("volume=%1dB").arg(clampedDb, 0, 'f', 1).toUtf8());
        } else {
            setMpvText("af", "");
        }
        return;
    }

    setMpvText("af", "");
    setMpvText("lavfi-complex", buildAudioMixFilter(m_audioTracks).toUtf8());
    if (restorePosition && m_loaded) {
        seekExact(m_position);
    }
#else
    (void)restorePosition;
#endif
}

qreal MpvItem::maxPanForZoom(qreal zoom)
{
    return (zoom <= 1.001)
        ? qreal(0.0)
        : std::clamp((zoom - 1.0) / (2.0 * zoom), qreal(0.0), qreal(0.5));
}

QRectF MpvItem::computeZoomedNodeRect() const
{
    const qreal w = width();
    const qreal h = height();
    const qreal z = std::clamp(m_zoomLevel, qreal(1.0), qreal(5.0));
    const qreal drawW = w * z;
    const qreal drawH = h * z;
    const qreal maxShiftX = (drawW - w) * 0.5;
    const qreal maxShiftY = (drawH - h) * 0.5;
    const qreal shiftX = std::clamp(m_panX * drawW, -maxShiftX, maxShiftX);
    const qreal shiftY = std::clamp(m_panY * drawH, -maxShiftY, maxShiftY);
    const QSizeF fitted = m_videoSize.isEmpty()
        ? QSizeF(drawW, drawH)
        : QSizeF(m_videoSize).scaled(drawW, drawH, Qt::KeepAspectRatio);
    return QRectF((w - fitted.width()) * 0.5 + shiftX, (h - fitted.height()) * 0.5 + shiftY,
                  fitted.width(), fitted.height());
}

QSize MpvItem::renderSize() const
{
    // What every graphics driver takes. Only odd files are larger.
    const QSize limit(4096, 4096);
    const QSize size = wantedSize();
    return size.boundedTo(limit) == size ? size : size.scaled(limit, Qt::KeepAspectRatio).expandedTo(QSize(2, 2));
}

QSize MpvItem::wantedSize() const
{
    const qreal dpr = window()->effectiveDevicePixelRatio();
    const QSizeF itemPixels(width() * dpr, height() * dpr);
    if (m_videoSize.isEmpty()) {
        return QSize(std::max(2, qRound(itemPixels.width())), std::max(2, qRound(itemPixels.height())));
    }
    constexpr qreal kOversizeLimit = 1.7;
    const QSizeF fitted = QSizeF(m_videoSize).scaled(itemPixels * std::max(m_zoomLevel, qreal(1.0)), Qt::KeepAspectRatio);
    if (m_videoSize.width() <= 1920 || m_videoSize.width() <= fitted.width() * kOversizeLimit) {
        return m_videoSize;
    }
    return QSize(std::max(2, qRound(fitted.width())), std::max(2, qRound(fitted.height())));
}

bool MpvItem::isAvailable() const { return m_available; }
QUrl MpvItem::source() const { return m_source; }
bool MpvItem::isLoaded() const { return m_loaded; }
bool MpvItem::isPlaying() const { return m_playing; }
double MpvItem::position() const { return m_position; }
double MpvItem::duration() const { return m_duration; }
double MpvItem::volume() const { return m_volume; }
double MpvItem::playbackSpeed() const { return m_playbackSpeed; }
bool MpvItem::isMuted() const { return m_muted; }
bool MpvItem::hwdecDisabled() const { return m_hwdecDisabled; }
bool MpvItem::trimRangeActive() const { return m_trimRangeActive; }
double MpvItem::trimStartSec() const { return m_trimStartSec; }
double MpvItem::trimEndSec() const { return m_trimEndSec; }
qreal MpvItem::zoomLevel() const { return m_zoomLevel; }
qreal MpvItem::panX() const { return m_panX; }
qreal MpvItem::panY() const { return m_panY; }

QVariantList MpvItem::audioTracks() const
{
    QVariantList list;
    list.reserve(m_audioTracks.size());
    for (int i = 0; i < m_audioTracks.size(); ++i) {
        const AudioTrackEntry& t = m_audioTracks.at(i);
        QVariantMap item;
        item.insert(QStringLiteral("id"), t.id);
        item.insert(QStringLiteral("index"), i);
        item.insert(QStringLiteral("title"), t.title);
        item.insert(QStringLiteral("lang"), t.lang);
        item.insert(QStringLiteral("codec"), t.codec);
        item.insert(QStringLiteral("channels"), t.channels);
        item.insert(QStringLiteral("enabled"), t.enabled);
        item.insert(QStringLiteral("gainDb"), t.gainDb);
        list.append(item);
    }
    return list;
}

void MpvItem::setSource(const QUrl& url)
{
    if (m_source == url) {
        return;
    }
    const bool wasPlaying = m_playing;
    const bool zoomReset = !qFuzzyCompare(m_zoomLevel, qreal(1.0)) ||
                           !qFuzzyIsNull(m_panX) ||
                           !qFuzzyIsNull(m_panY);
    m_source = url;
    if (m_audioMixTimer) {
        m_audioMixTimer->stop();
    }
    if (m_trimClampTimer) {
        m_trimClampTimer->stop();
    }
    m_zoomLevel = 1.0;
    m_panX = 0.0;
    m_panY = 0.0;
    m_loaded = false;
    m_playing = false;
    m_eofReached = false;
    m_initialLoadResetPending = false;
    m_postLoadRestartPending = false;
    m_postLoadGuardUntilMs = 0;
    m_postLoadSnapCount = 0;
    m_lastTrimLoopSeekMs = 0;
    m_position = 0.0;
    m_duration = 0.0;
    m_audioTracks.clear();
    m_previewGainDirty = false;
    m_needsBufferClear = true;
    m_frameDirty.store(true);
    m_resumeAfterScrub = false;
    finishScrub();
    m_scrubFrames->clear();
    setPlaybackSpeed(1.0);
    emit sourceChanged();
    emit loadedChanged();
    if (wasPlaying) {
        emit playingChanged();
    }
    if (zoomReset) {
        emit zoomPanChanged();
    }
    emit positionChanged();
    emit durationChanged();
    emit audioTracksChanged();
    loadPendingSource();
}

void MpvItem::loadPendingSource()
{
#ifdef FRAGMAN_HAS_LIBMPV
    if (!m_mpv) {
        return;
    }
    if (m_source.isEmpty()) {
        stop();
        return;
    }

    const QString path = m_source.isLocalFile() ? m_source.toLocalFile() : m_source.toString();
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        stop();
        return;
    }

    m_stopped = false;
    m_needsBufferClear = true;
    m_frameDirty.store(true);
    m_position = 0.0;
    m_eofReached = false;
    m_initialLoadResetPending = true;
    m_postLoadRestartPending = false;
    m_postLoadGuardUntilMs = 0;
    m_postLoadSnapCount = 0;
    m_lastTrimLoopSeekMs = 0;
    ++m_loadRound;
    setPaused(true);
    setMpvText("lavfi-complex", "");
    setMpvText("af", "");
    setMpvText("aid", "auto");

    const QByteArray pathUtf8 = path.toUtf8();
    const char* cmd[] = {"loadfile", pathUtf8.constData(), "replace", nullptr};
    mpv_command_async(m_mpv, 0, cmd);
#endif
}

void MpvItem::setVolume(double volume)
{
    const double clamped = std::clamp(volume, 0.0, 150.0);
    if (std::abs(m_volume - clamped) < 0.1) {
        return;
    }
    m_volume = clamped;
#ifdef FRAGMAN_HAS_LIBMPV
    if (m_mpv) {
        double targetVol = m_volume;
        mpv_set_property_async(m_mpv, 0, "volume", MPV_FORMAT_DOUBLE, &targetVol);
    }
#endif
    emit volumeChanged();
}

void MpvItem::setPlaybackSpeed(double speed)
{
    const double clamped = std::clamp(speed, 0.25, 2.0);
    if (std::abs(m_playbackSpeed - clamped) < 0.01) {
        return;
    }
    m_playbackSpeed = clamped;
#ifdef FRAGMAN_HAS_LIBMPV
    if (m_mpv) {
        mpv_set_property_async(m_mpv, 0, "speed", MPV_FORMAT_DOUBLE, &m_playbackSpeed);
    }
#endif
    emit playbackSpeedChanged();
}

void MpvItem::setMuted(bool muted)
{
    if (m_muted == muted) {
        return;
    }
    m_muted = muted;
#ifdef FRAGMAN_HAS_LIBMPV
    if (m_mpv) {
        int flag = m_muted ? 1 : 0;
        mpv_set_property_async(m_mpv, 0, "mute", MPV_FORMAT_FLAG, &flag);
    }
#endif
    emit mutedChanged();
}

void MpvItem::setHwdecDisabled(bool disabled)
{
    if (m_hwdecDisabled == disabled) {
        return;
    }
    m_hwdecDisabled = disabled;
    setMpvText("hwdec", m_hwdecDisabled ? "no" : "auto-copy-safe");
    emit hwdecDisabledChanged();
}

bool MpvItem::hasEffectiveTrimRange() const
{
    return m_trimRangeActive && m_trimEndSec > (m_trimStartSec + 0.05);
}

void MpvItem::scheduleTrimClamp()
{
    if (!m_loaded || !hasEffectiveTrimRange()) {
        return;
    }
    if (m_trimClampTimer) {
        m_trimClampTimer->start();
    } else {
        applyTrimClampNow();
    }
}

void MpvItem::applyTrimClampNow()
{
    if (!m_loaded || m_scrubbing || !hasEffectiveTrimRange()) {
        return;
    }
    if (m_position < m_trimStartSec - 0.04) {
        m_lastTrimLoopSeekMs = QDateTime::currentMSecsSinceEpoch();
        seek(m_trimStartSec);
    } else if (m_position > m_trimEndSec + 0.04) {
        m_lastTrimLoopSeekMs = QDateTime::currentMSecsSinceEpoch();
        seek(m_playing ? m_trimStartSec : m_trimEndSec);
    }
}

void MpvItem::seekExact(double seconds)
{
#ifdef FRAGMAN_HAS_LIBMPV
    if (!m_mpv || !m_loaded) {
        return;
    }
    const double upper = (m_duration > 0.0) ? m_duration : std::max(0.0, seconds);
    const double clamped = std::clamp(seconds, 0.0, upper);
    const QByteArray secStr = QByteArray::number(clamped, 'f', 3);
    const char* cmd[] = {"seek", secStr.constData(), "absolute+exact", nullptr};
    mpv_command_async(m_mpv, 0, cmd);
    m_eofReached = false;
    if (std::abs(m_position - clamped) >= 0.005) {
        m_position = clamped;
        emit positionChanged();
    }
#else
    (void)seconds;
#endif
}

void MpvItem::setTrimRangeActive(bool active)
{
    if (m_trimRangeActive == active) {
        return;
    }
    m_trimRangeActive = active;
    emit trimBoundsChanged();
    if (m_trimRangeActive && m_loaded && hasEffectiveTrimRange() &&
        (m_position < m_trimStartSec - 0.04 || m_position > m_trimEndSec + 0.04)) {
        scheduleTrimClamp();
    }
}

void MpvItem::setTrimStartSec(double sec)
{
    const double normalized = std::max(0.0, sec);
    if (std::abs(m_trimStartSec - normalized) < 0.005) {
        return;
    }
    m_trimStartSec = normalized;
    emit trimBoundsChanged();
    if (m_loaded && hasEffectiveTrimRange() && m_position < m_trimStartSec - 0.04) {
        scheduleTrimClamp();
    }
}

void MpvItem::setTrimEndSec(double sec)
{
    const double normalized = std::max(0.0, sec);
    if (std::abs(m_trimEndSec - normalized) < 0.005) {
        return;
    }
    m_trimEndSec = normalized;
    emit trimBoundsChanged();
    if (m_loaded && hasEffectiveTrimRange() && m_position > m_trimEndSec + 0.04) {
        scheduleTrimClamp();
    }
}

void MpvItem::setZoomLevel(qreal zoom)
{
    const qreal clamped = std::clamp(zoom, qreal(1.0), qreal(5.0));
    const qreal maxPan = maxPanForZoom(clamped);
    const qreal nextPanX = std::clamp(m_panX, -maxPan, maxPan);
    const qreal nextPanY = std::clamp(m_panY, -maxPan, maxPan);
    if (qFuzzyCompare(m_zoomLevel, clamped) &&
        qFuzzyCompare(qreal(1.0) + m_panX, qreal(1.0) + nextPanX) &&
        qFuzzyCompare(qreal(1.0) + m_panY, qreal(1.0) + nextPanY)) {
        return;
    }
    m_zoomLevel = clamped;
    m_panX = nextPanX;
    m_panY = nextPanY;
    update();
    emit zoomPanChanged();
}

void MpvItem::setPanX(qreal pan)
{
    const qreal maxPan = maxPanForZoom(m_zoomLevel);
    const qreal clamped = std::clamp(pan, -maxPan, maxPan);
    if (qFuzzyCompare(qreal(1.0) + m_panX, qreal(1.0) + clamped)) {
        return;
    }
    m_panX = clamped;
    update();
    emit zoomPanChanged();
}

void MpvItem::setPanY(qreal pan)
{
    const qreal maxPan = maxPanForZoom(m_zoomLevel);
    const qreal clamped = std::clamp(pan, -maxPan, maxPan);
    if (qFuzzyCompare(qreal(1.0) + m_panY, qreal(1.0) + clamped)) {
        return;
    }
    m_panY = clamped;
    update();
    emit zoomPanChanged();
}

void MpvItem::play()
{
#ifdef FRAGMAN_HAS_LIBMPV
    if (!m_mpv) {
        return;
    }
    m_postLoadRestartPending = false;
    m_postLoadGuardUntilMs = 0;
    if (hasEffectiveTrimRange()) {
        if (m_eofReached || m_position < m_trimStartSec - 0.05 || m_position >= m_trimEndSec - 0.05) {
            m_lastTrimLoopSeekMs = QDateTime::currentMSecsSinceEpoch();
            seekExact(m_trimStartSec);
        }
    } else if (m_eofReached) {
        seekExact(0.0);
    }
    setPaused(false);
#endif
}

void MpvItem::pause()
{
    setPaused(true);
}

void MpvItem::togglePlayPause()
{
    if (m_playing) {
        pause();
    } else {
        play();
    }
}

void MpvItem::seek(double seconds)
{
#ifdef FRAGMAN_HAS_LIBMPV
    if (!m_mpv || !m_loaded) {
        return;
    }
    m_postLoadRestartPending = false;
    m_postLoadGuardUntilMs = 0;
    m_eofReached = false;
    const double clamped = std::clamp(seconds, 0.0, std::max(0.0, m_duration));
    const QByteArray secStr = QByteArray::number(clamped, 'f', 3);
    const char* cmd[] = {"seek", secStr.constData(), "absolute+exact", nullptr};
    mpv_command_async(m_mpv, 0, cmd);
#else
    (void)seconds;
#endif
}

void MpvItem::prepareScrub()
{
#ifdef FRAGMAN_HAS_LIBMPV
    if (!m_mpv || !m_loaded || !m_source.isLocalFile()) {
        return;
    }
    // The prepared pictures would show HLG video in the wrong colours.
    if (m_gamma != "hlg") {
        m_scrubFrames->load(m_source.toLocalFile(), m_duration, m_gamma == "pq");
    }
#endif
}

void MpvItem::scrub(double seconds, bool settled)
{
    if (!m_loaded) {
        return;
    }
    if (!m_scrubbing) {
        m_scrubbing = true;
        m_resumeAfterScrub = false;
    } else if (m_playing && !settled) {
        m_resumeAfterScrub = true;
        pause();
    }
    m_scrubSettled = settled;
    if (const QByteArray quick = m_scrubFrames->at(seconds); !quick.isEmpty()) {
        showScrubFrame(quick);
        m_position = seconds;
        emit positionChanged();
        if (!settled) {
            m_nextScrub = seconds;
            m_scrubRest->start();
            return;
        }
    }
    m_scrubRest->stop();
    m_nextScrub.reset();
    if (m_scrubInFlight) {
        m_nextScrub = seconds;
    } else {
        sendScrub(seconds);
    }
}

void MpvItem::sendScrub(double seconds)
{
    m_scrubInFlight = true;
    m_scrubGuard->start();
    seek(seconds);
}

void MpvItem::scrubArrived()
{
    if (!m_scrubInFlight) {
        return;
    }
    m_scrubInFlight = false;
    m_scrubGuard->stop();
    if (m_scrubRest->isActive()) {
        return;
    }
    if (m_nextScrub) {
        sendScrub(*std::exchange(m_nextScrub, std::nullopt));
        return;
    }
    hideScrubImage();
    if (m_scrubSettled) {
        finishScrub();
    }
}

void MpvItem::showScrubFrame(const QByteArray& jpeg)
{
    if (m_scrubDecoding) {
        m_nextScrubFrame = jpeg;
        return;
    }
    m_scrubDecoding = true;
    m_scrubDecoder.start([this, jpeg, round = m_scrubRound]() {
        QImage image = QImage::fromData(jpeg, "JPG").convertToFormat(QImage::Format_RGBA8888_Premultiplied);
        QMetaObject::invokeMethod(this, [this, round, image = std::move(image)]() {
            m_scrubDecoding = false;
            if (round == m_scrubRound && !image.isNull()) {
                m_scrubImage = image;
                m_scrubImageShown = false;
                update();
            }
            if (!m_nextScrubFrame.isEmpty()) {
                showScrubFrame(std::exchange(m_nextScrubFrame, QByteArray()));
            }
        }, Qt::QueuedConnection);
    });
}

void MpvItem::hideScrubImage()
{
    ++m_scrubRound;
    m_nextScrubFrame.clear();
    if (!m_scrubImage.isNull()) {
        m_scrubImage = QImage();
        m_frameDirty.store(true);
        update();
    }
}

void MpvItem::finishScrub()
{
    const bool resume = m_resumeAfterScrub && m_loaded;
    m_scrubbing = false;
    m_scrubSettled = false;
    m_scrubInFlight = false;
    m_resumeAfterScrub = false;
    m_nextScrub.reset();
    m_scrubGuard->stop();
    m_scrubRest->stop();
    hideScrubImage();
    if (resume) {
        play();
    }
}

void MpvItem::seekRelative(double deltaSeconds)
{
#ifdef FRAGMAN_HAS_LIBMPV
    if (!m_mpv || !m_loaded) {
        return;
    }
    m_postLoadRestartPending = false;
    m_postLoadGuardUntilMs = 0;
    m_eofReached = false;
    const QByteArray deltaStr = QByteArray::number(deltaSeconds, 'f', 3);
    const char* cmd[] = {"seek", deltaStr.constData(), "relative+exact", nullptr};
    mpv_command_async(m_mpv, 0, cmd);
#else
    (void)deltaSeconds;
#endif
}

void MpvItem::stepFrameForward()
{
#ifdef FRAGMAN_HAS_LIBMPV
    if (!m_mpv || !m_loaded) {
        return;
    }
    m_postLoadRestartPending = false;
    m_postLoadGuardUntilMs = 0;
    const char* cmd[] = {"frame-step", nullptr};
    mpv_command_async(m_mpv, 0, cmd);
#endif
}

void MpvItem::stepFrameBackward()
{
#ifdef FRAGMAN_HAS_LIBMPV
    if (!m_mpv || !m_loaded) {
        return;
    }
    m_postLoadRestartPending = false;
    m_postLoadGuardUntilMs = 0;
    const char* cmd[] = {"frame-back-step", nullptr};
    mpv_command_async(m_mpv, 0, cmd);
#endif
}

void MpvItem::stop()
{
#ifdef FRAGMAN_HAS_LIBMPV
    if (m_mpv) {
        const char* cmd[] = {"stop", nullptr};
        mpv_command_async(m_mpv, 0, cmd);
    }
#endif
    if (m_audioMixTimer) {
        m_audioMixTimer->stop();
    }
    if (m_trimClampTimer) {
        m_trimClampTimer->stop();
    }
    const bool zoomReset = !qFuzzyCompare(m_zoomLevel, qreal(1.0)) ||
                           !qFuzzyIsNull(m_panX) ||
                           !qFuzzyIsNull(m_panY);
    m_initialLoadResetPending = false;
    m_postLoadRestartPending = false;
    m_postLoadGuardUntilMs = 0;
    m_postLoadSnapCount = 0;
    m_lastTrimLoopSeekMs = 0;
    m_eofReached = false;
    m_zoomLevel = 1.0;
    m_panX = 0.0;
    m_panY = 0.0;
    m_loaded = false;
    m_playing = false;
    m_stopped = true;
    m_needsBufferClear = true;
    m_frameDirty.store(false);
    m_swBuffer = QImage();
    m_resumeAfterScrub = false;
    finishScrub();
    m_scrubFrames->clear();
    setPlaybackSpeed(1.0);
    emit loadedChanged();
    emit playingChanged();
    if (zoomReset) {
        emit zoomPanChanged();
    }
    update();
}

void MpvItem::zoomBy(qreal factor)
{
    setZoomLevel(m_zoomLevel * factor);
}

void MpvItem::zoomAt(qreal factor, qreal normX, qreal normY)
{
    const qreal oldZoom = m_zoomLevel;
    const qreal nextZoom = std::clamp(oldZoom * factor, qreal(1.0), qreal(5.0));
    const qreal maxPan = maxPanForZoom(nextZoom);
    qreal nextPanX = 0.0;
    qreal nextPanY = 0.0;
    if (nextZoom > 1.001) {
        const qreal cx = std::clamp(normX, qreal(0.0), qreal(1.0)) - 0.5;
        const qreal cy = std::clamp(normY, qreal(0.0), qreal(1.0)) - 0.5;
        const qreal delta = (1.0 / nextZoom) - (1.0 / oldZoom);
        nextPanX = std::clamp(m_panX + cx * delta, -maxPan, maxPan);
        nextPanY = std::clamp(m_panY + cy * delta, -maxPan, maxPan);
    }
    if (qFuzzyCompare(oldZoom, nextZoom) &&
        qFuzzyCompare(qreal(1.0) + m_panX, qreal(1.0) + nextPanX) &&
        qFuzzyCompare(qreal(1.0) + m_panY, qreal(1.0) + nextPanY)) {
        return;
    }
    m_zoomLevel = nextZoom;
    m_panX = nextPanX;
    m_panY = nextPanY;
    update();
    emit zoomPanChanged();
}

void MpvItem::panBy(qreal dx, qreal dy)
{
    if (m_zoomLevel <= 1.001) {
        return;
    }
    const qreal maxPan = maxPanForZoom(m_zoomLevel);
    const qreal nextX = std::clamp(m_panX + dx, -maxPan, maxPan);
    const qreal nextY = std::clamp(m_panY + dy, -maxPan, maxPan);
    if (qFuzzyCompare(qreal(1.0) + nextX, qreal(1.0) + m_panX) &&
        qFuzzyCompare(qreal(1.0) + nextY, qreal(1.0) + m_panY)) {
        return;
    }
    m_panX = nextX;
    m_panY = nextY;
    update();
    emit zoomPanChanged();
}

void MpvItem::resetZoomPan()
{
    m_zoomLevel = 1.0;
    m_panX = 0.0;
    m_panY = 0.0;
    update();
    emit zoomPanChanged();
}

void MpvItem::setTrackEnabled(int trackId, bool enabled)
{
    for (AudioTrackEntry& t : m_audioTracks) {
        if (t.id == trackId) {
            if (t.enabled == enabled) {
                return;
            }
            t.enabled = enabled;
            applyAudioMixing();
            emit audioTracksChanged();
            return;
        }
    }
}

bool MpvItem::updateTrackGainDbInternal(int trackId, double gainDb, bool applyNow)
{
    const double clamped = std::clamp(gainDb, -24.0, 12.0);
    for (AudioTrackEntry& t : m_audioTracks) {
        if (t.id == trackId) {
            if (std::abs(t.gainDb - clamped) < 0.05) {
                return false;
            }
            t.gainDb = clamped;
            if (applyNow) {
                applyAudioMixing();
            } else if (m_audioMixTimer && !m_audioMixTimer->isActive()) {
                m_audioMixTimer->start();
            }
            return true;
        }
    }
    return false;
}

void MpvItem::previewTrackGainDb(int trackId, double gainDb)
{
    const double clamped = std::clamp(gainDb, -24.0, 12.0);
    for (AudioTrackEntry& t : m_audioTracks) {
        if (t.id == trackId) {
            if (std::abs(t.gainDb - clamped) >= 0.05) {
                t.gainDb = clamped;
                m_previewGainDirty = true;
            }
            return;
        }
    }
}

void MpvItem::setTrackGainDb(int trackId, double gainDb)
{
    if (m_audioMixTimer && m_audioMixTimer->isActive()) {
        m_audioMixTimer->stop();
    }
    const bool changed = updateTrackGainDbInternal(trackId, gainDb, true);
    if (changed) {
        m_previewGainDirty = false;
        emit audioTracksChanged();
    } else if (m_previewGainDirty) {
        m_previewGainDirty = false;
        applyAudioMixing();
        emit audioTracksChanged();
    }
}

void MpvItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        m_frameDirty.store(true);
        update();
    }
}

void MpvItem::releaseResources()
{
    m_swBuffer = QImage();
    m_frameDirty.store(true);
    if (!m_scrubbing) {
        m_scrubFrames->clear();
    }
    QQuickItem::releaseResources();
}

QSGNode* MpvItem::updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData*)
{
#ifdef FRAGMAN_HAS_LIBMPV
    if (m_stopped || (!m_loaded && m_source.isEmpty())) {
        delete oldNode;
        m_swBuffer = QImage();
        return nullptr;
    }
    if (!m_renderCtx || !window()) {
        return oldNode;
    }
    if (width() < 2.0 || height() < 2.0) {
        return oldNode;
    }

    const QSize target = renderSize();
    const int targetW = target.width();
    const int targetH = target.height();

    const uint64_t mpvFlags = mpv_render_context_update(m_renderCtx);
    const bool hasNewMpvFrame = (mpvFlags & MPV_RENDER_UPDATE_FRAME) != 0;
    const bool sizeChanged = (m_swBuffer.size() != QSize(targetW, targetH));
    const bool needsClear = sizeChanged || m_needsBufferClear;
    const bool dirty = m_frameDirty.exchange(false);

    auto* node = static_cast<QSGSimpleTextureNode*>(oldNode);
    const bool showSmall = !m_scrubImage.isNull() && node;
    if (showSmall && !hasNewMpvFrame && !needsClear) {
        if (!m_scrubImageShown) {
            showImage(node, m_scrubImage);
            m_scrubImageShown = true;
        }
        node->setRect(computeZoomedNodeRect());
        return node;
    }
    if (!(hasNewMpvFrame || needsClear || !node || dirty)) {
        const QRectF targetRect = computeZoomedNodeRect();
        if (node->rect() != targetRect) {
            node->setRect(targetRect);
        }
        return node;
    }

    if (sizeChanged) {
        m_swBuffer = QImage(targetW, targetH, QImage::Format_RGBA8888_Premultiplied);
    }
    if (needsClear) {
        m_swBuffer.fill(QColor(QStringLiteral("#07080a")));
        m_needsBufferClear = false;
    }

    static constexpr quint32 kOpaqueAlpha = Q_BYTE_ORDER == Q_LITTLE_ENDIAN ? 0xFF000000u : 0x000000FFu;
    int sizeArr[2] = {targetW, targetH};
    char swFormat[] = "rgba";
    int blockForTargetTime = 0;
    std::size_t stride = static_cast<std::size_t>(m_swBuffer.bytesPerLine());
    void* pixels = m_swBuffer.bits();

    mpv_render_param params[]{
        {MPV_RENDER_PARAM_SW_SIZE, sizeArr},
        {MPV_RENDER_PARAM_SW_FORMAT, swFormat},
        {MPV_RENDER_PARAM_SW_STRIDE, &stride},
        {MPV_RENDER_PARAM_SW_POINTER, pixels},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &blockForTargetTime},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };

    if (mpv_render_context_render(m_renderCtx, params) < 0) {
        return oldNode;
    }
    const auto* firstPixel = static_cast<const uchar*>(pixels);
    const bool opaque = m_videoSize == target && firstPixel[3] == 0xFF;
    for (int y = 0; !opaque && y < targetH; ++y) {
        auto* line = reinterpret_cast<quint32*>(static_cast<uchar*>(pixels) + static_cast<std::size_t>(y) * stride);
        for (int x = 0; x < targetW; ++x) {
            line[x] |= kOpaqueAlpha;
        }
    }

    if (!node) {
        node = new QSGSimpleTextureNode();
        node->setOwnsTexture(true);
        node->setFiltering(QSGTexture::Linear);
    }

    showImage(node, showSmall ? m_scrubImage : m_swBuffer);
    m_scrubImageShown = showSmall;
    node->setRect(computeZoomedNodeRect());
    return node;
#else
    return oldNode;
#endif
}

void MpvItem::showImage(QSGSimpleTextureNode* node, const QImage& image)
{
    auto* texture = dynamic_cast<FrameTexture*>(node->texture());
    if (!texture) {
        texture = FrameTexture::create(window());
        if (!texture) {
            if (QSGTexture* copy = window()->createTextureFromImage(image, QQuickWindow::TextureIsOpaque)) {
                node->setTexture(copy);
            }
            return;
        }
        texture->setImage(image);
        node->setTexture(texture);
        return;
    }
    texture->setImage(image);
    node->markDirty(QSGNode::DirtyMaterial);
}

}
