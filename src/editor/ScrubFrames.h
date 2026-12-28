#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QString>

#include <memory>

class QProcess;

namespace fragman {

// Small pictures of a whole clip, kept in memory while it is open. Dragging along the timeline shows them
// right away; finding the exact picture in the video takes about a tenth of a second each time.
class ScrubFrames : public QObject {
public:
    explicit ScrubFrames(QObject* parent = nullptr);
    ~ScrubFrames() override;

    void load(const QString& path, double durationSec, bool hdr);
    void clear();
    // The picture at that moment as JPEG, empty while it is not ready.
    QByteArray at(double seconds) const;
    int count() const { return static_cast<int>(m_frames.size()); }

private:
    void takeFrames();
    void endProcess();

    std::unique_ptr<QProcess> m_process;
    QString m_path;
    QByteArray m_pending;
    QList<QByteArray> m_frames;
    qsizetype m_bytes = 0;
    double m_rate = 0.0;
};

}
