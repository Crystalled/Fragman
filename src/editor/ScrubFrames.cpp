#include "editor/ScrubFrames.h"

#include "library/HdrColors.h"
#include "library/Thumbnailer.h"

#include <QProcess>
#include <QThread>

#include <algorithm>
#include <cmath>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/resource.h>
#endif

namespace fragman {

namespace {

constexpr double kLongestClipSec = 300.0;
constexpr double kMostFrames = 480.0;
constexpr double kFramesPerSecond = 24.0;
constexpr qsizetype kMostBytes = 16 * 1024 * 1024;

}

ScrubFrames::ScrubFrames(QObject* parent) : QObject(parent) {}

ScrubFrames::~ScrubFrames() { clear(); }

void ScrubFrames::endProcess()
{
    if (!m_process) {
        return;
    }
    QProcess* process = m_process.release();
    process->disconnect(this);
    if (process->state() == QProcess::NotRunning) {
        process->deleteLater();
        return;
    }
    QObject::connect(process, &QProcess::finished, process, &QObject::deleteLater);
    QObject::connect(process, &QProcess::errorOccurred, process, [process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process->deleteLater();
        }
    });
    process->kill();
}

void ScrubFrames::clear()
{
    endProcess();
    m_path.clear();
    m_pending.clear();
    m_frames.clear();
    m_bytes = 0;
    m_rate = 0.0;
}

void ScrubFrames::load(const QString& path, double durationSec, bool isHdr)
{
    if (path == m_path) {
        return;
    }
    clear();
    const QString ffmpeg = Thumbnailer::resolveFfmpegExecutable();
    if (ffmpeg.isEmpty() || durationSec <= 0.2 || durationSec > kLongestClipSec) {
        return;
    }
    QString colors;
    if (isHdr) {
        colors = hdr::toSdrFilter();
        if (colors.isEmpty()) {
            return;
        }
        colors += QLatin1Char(',');
    }
    m_path = path;
    m_rate = std::min(kFramesPerSecond, kMostFrames / durationSec);

    m_process = std::make_unique<QProcess>();
#ifdef _WIN32
    m_process->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
        args->flags |= CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS;
    });
#else
    m_process->setChildProcessModifier([]() { setpriority(PRIO_PROCESS, 0, 10); });
#endif
    m_process->setProcessEnvironment(Thumbnailer::childEnvironment(ffmpeg));
    m_process->setStandardErrorFile(QProcess::nullDevice());
    connect(m_process.get(), &QProcess::readyReadStandardOutput, this, &ScrubFrames::takeFrames);
    m_process->start(ffmpeg, {
        QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-nostdin"),
        QStringLiteral("-threads"), QString::number(std::max(2, QThread::idealThreadCount() / 2)),
        QStringLiteral("-i"), path,
        QStringLiteral("-map"), QStringLiteral("0:v:0"),
        QStringLiteral("-vf"),
        QStringLiteral("fps=%1,").arg(m_rate, 0, 'f', 4) + colors +
            QStringLiteral("scale='min(640,iw)':-2:flags=fast_bilinear:out_color_matrix=bt601:out_range=full,format=yuvj420p"),
        QStringLiteral("-c:v"), QStringLiteral("mjpeg"), QStringLiteral("-q:v"), QStringLiteral("4"),
        QStringLiteral("-f"), QStringLiteral("image2pipe"), QStringLiteral("pipe:1")}, QIODevice::ReadOnly);
}

void ScrubFrames::takeFrames()
{
    static const QByteArray kEnd = QByteArray::fromHex("ffd9");
    const qsizetype searchFrom = std::max<qsizetype>(0, m_pending.size() - 1);
    m_pending += m_process->readAllStandardOutput();
    qsizetype start = 0;
    qsizetype end = m_pending.indexOf(kEnd, searchFrom);
    while (end >= 0) {
        m_frames.append(m_pending.mid(start, end + 2 - start));
        m_bytes += m_frames.last().size();
        start = end + 2;
        end = m_pending.indexOf(kEnd, start);
    }
    m_pending.remove(0, start);
    // The rest of the clip is looked up in the video.
    if (m_bytes + m_pending.size() > kMostBytes || m_frames.size() > kMostFrames + kFramesPerSecond) {
        m_pending.clear();
        endProcess();
    }
}

QByteArray ScrubFrames::at(double seconds) const
{
    const auto index = static_cast<qsizetype>(std::lround(std::max(0.0, seconds) * m_rate));
    // The last picture also stands for the moment after it; anything further has not arrived yet.
    if (m_frames.isEmpty() || index > m_frames.size()) {
        return {};
    }
    return m_frames.at(std::min(index, m_frames.size() - 1));
}

}
