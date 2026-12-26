#include "core/AppCore.h"
#include "capture/ICaptureBackend.h"
#include "core/ConfigManager.h"
#include "editor/ExportQueue.h"

#include <QDir>
#include <QFile>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__linux__)
#include <QProcess>
#endif

namespace {

#ifdef __linux__
QString readTrimmedTextFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }
    return QString::fromUtf8(file.readLine()).trimmed();
}

QString lookupLinuxCpuName()
{
    QFile cpuinfo(QStringLiteral("/proc/cpuinfo"));
    if (!cpuinfo.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }
    while (!cpuinfo.atEnd()) {
        const QString line = QString::fromUtf8(cpuinfo.readLine());
        if (line.startsWith(QStringLiteral("model name"))) {
            const int colon = line.indexOf(QLatin1Char(':'));
            if (colon >= 0) {
                const QString name = line.mid(colon + 1).simplified();
                if (!name.isEmpty()) {
                    return name;
                }
            }
        }
    }
    return {};
}

QString normalizeHexPciId(QString id)
{
    id = id.trimmed().toLower();
    if (id.startsWith(QStringLiteral("0x"))) {
        id = id.mid(2);
    }
    return id;
}

QString lookupPciIdsDeviceName(const QString& vendorHex, const QString& deviceHex)
{
    if (vendorHex.isEmpty() || deviceHex.isEmpty()) {
        return {};
    }

    QFile pciIds(QStringLiteral("/usr/share/hwdata/pci.ids"));
    if (!pciIds.open(QIODevice::ReadOnly | QIODevice::Text)) {
        pciIds.setFileName(QStringLiteral("/usr/share/misc/pci.ids"));
        if (!pciIds.open(QIODevice::ReadOnly | QIODevice::Text)) {
            return {};
        }
    }

    const QString vendorPrefix = vendorHex + QStringLiteral("  ");
    const QString devicePrefix = QLatin1Char('\t') + deviceHex + QStringLiteral("  ");
    bool inVendor = false;
    QString rawDeviceName;

    while (!pciIds.atEnd()) {
        const QString line = QString::fromUtf8(pciIds.readLine());
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
            continue;
        }
        if (!line.startsWith(QLatin1Char('\t'))) {
            if (inVendor) {
                break;
            }
            if (line.startsWith(vendorPrefix)) {
                inVendor = true;
            }
            continue;
        }
        if (inVendor && line.startsWith(devicePrefix)) {
            rawDeviceName = line.mid(devicePrefix.size()).simplified();
            break;
        }
    }

    if (rawDeviceName.isEmpty()) {
        return {};
    }

    QString friendly = rawDeviceName;
    const int openBracket = rawDeviceName.indexOf(QLatin1Char('['));
    const int closeBracket = rawDeviceName.indexOf(QLatin1Char(']'), openBracket + 1);
    if (openBracket >= 0 && closeBracket > openBracket + 1) {
        friendly = rawDeviceName.mid(openBracket + 1, closeBracket - openBracket - 1).simplified();
    }

    QString vendorShort;
    if (vendorHex == QStringLiteral("1002")) {
        vendorShort = QStringLiteral("AMD");
    } else if (vendorHex == QStringLiteral("10de")) {
        vendorShort = QStringLiteral("NVIDIA");
    } else if (vendorHex == QStringLiteral("8086")) {
        vendorShort = QStringLiteral("Intel");
    }

    if (!vendorShort.isEmpty() && !friendly.contains(vendorShort, Qt::CaseInsensitive)) {
        return vendorShort + QLatin1Char(' ') + friendly;
    }
    return friendly;
}

QString lookupLinuxGpuName()
{
    QDir drmDir(QStringLiteral("/sys/class/drm"));
    const QStringList entries = drmDir.entryList({QStringLiteral("card*")}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    QString firstGpu;
    for (const QString& entry : entries) {
        if (entry.contains(QLatin1Char('-'))) {
            continue;
        }
        const QString devDir = drmDir.filePath(entry + QStringLiteral("/device"));
        const QString pciClass = readTrimmedTextFile(devDir + QStringLiteral("/class")).toLower();
        if (!pciClass.isEmpty() && !pciClass.startsWith(QStringLiteral("0x03"))) {
            continue;
        }
        const QString vendorHex = normalizeHexPciId(readTrimmedTextFile(devDir + QStringLiteral("/vendor")));
        const QString deviceHex = normalizeHexPciId(readTrimmedTextFile(devDir + QStringLiteral("/device")));
        const QString resolved = lookupPciIdsDeviceName(vendorHex, deviceHex);
        if (resolved.isEmpty()) {
            continue;
        }
        const QString bootVga = readTrimmedTextFile(devDir + QStringLiteral("/boot_vga"));
        if (bootVga == QStringLiteral("1")) {
            return resolved;
        }
        if (firstGpu.isEmpty()) {
            firstGpu = resolved;
        }
    }
    if (!firstGpu.isEmpty()) {
        return firstGpu;
    }

    QProcess lspci;
    lspci.start(QStringLiteral("lspci"), {});
    if (lspci.waitForFinished(1500) && lspci.exitStatus() == QProcess::NormalExit && lspci.exitCode() == 0) {
        const QString output = QString::fromUtf8(lspci.readAllStandardOutput());
        for (const QString& line : output.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            if (line.contains(QStringLiteral("VGA compatible controller:"), Qt::CaseInsensitive) ||
                line.contains(QStringLiteral("3D controller:"), Qt::CaseInsensitive) ||
                line.contains(QStringLiteral("Display controller:"), Qt::CaseInsensitive)) {
                const int firstColon = line.indexOf(QLatin1Char(':'));
                const int secondColon = (firstColon >= 0) ? line.indexOf(QLatin1Char(':'), firstColon + 1) : -1;
                if (secondColon >= 0) {
                    const QString desc = line.mid(secondColon + 1).simplified();
                    if (!desc.isEmpty()) {
                        return desc;
                    }
                }
            }
        }
    }
    return {};
}
#endif

}

namespace fragman {

void AppCore::refreshEncoderMetadata()
{
    m_detectedEncoders.clear();
    m_supportedCodecs.clear();
    m_hasHardwareEncoder = false;
    m_primaryGpuEncoderLabel.clear();

#ifdef _WIN32
    if (m_detectedCpuName.isEmpty()) {
        wchar_t cpuBuf[256]{};
        DWORD cpuBufSize = sizeof(cpuBuf);
        if (RegGetValueW(
                HKEY_LOCAL_MACHINE,
                L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                L"ProcessorNameString",
                RRF_RT_REG_SZ,
                nullptr,
                cpuBuf,
                &cpuBufSize) == ERROR_SUCCESS) {
            m_detectedCpuName = QString::fromWCharArray(cpuBuf).simplified();
        }
    }
    if (m_detectedGpuName.isEmpty()) {
        DISPLAY_DEVICEW dd{};
        dd.cb = sizeof(dd);
        for (DWORD idx = 0; EnumDisplayDevicesW(nullptr, idx, &dd, 0); ++idx) {
            if ((dd.StateFlags & DISPLAY_DEVICE_ACTIVE) != 0) {
                const QString name = QString::fromWCharArray(dd.DeviceString).simplified();
                if (!name.isEmpty()) {
                    m_detectedGpuName = name;
                    if ((dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) != 0) {
                        break;
                    }
                }
            }
            dd = {};
            dd.cb = sizeof(dd);
        }
    }
#elif defined(__linux__)
    if (m_detectedCpuName.isEmpty()) {
        m_detectedCpuName = lookupLinuxCpuName();
    }
    if (m_detectedGpuName.isEmpty()) {
        m_detectedGpuName = lookupLinuxGpuName();
    }
#endif

    if (!m_captureBackend) {
        m_supportedCodecs = {QStringLiteral("h264")};
        m_recommendedEncoder = QStringLiteral("x264");
        m_recommendedCodec = QStringLiteral("h264");
        return;
    }

    const EncoderCapabilities caps = m_captureBackend->detectHardwareEncoders();
    for (const std::string& label : caps.supportedLabels()) {
        m_detectedEncoders.append(QString::fromStdString(label));
    }

    m_hasHardwareEncoder = caps.hasNvenc() || caps.hasAmf() || caps.hasQsv() || caps.hasVaapi();
    if (caps.hasNvenc()) {
        m_primaryGpuEncoderLabel = QStringLiteral("NVENC");
    } else if (caps.hasAmf()) {
        m_primaryGpuEncoderLabel = QStringLiteral("AMF");
    } else if (caps.hasQsv()) {
        m_primaryGpuEncoderLabel = QStringLiteral("QSV");
    } else if (caps.hasVaapi()) {
        m_primaryGpuEncoderLabel = QStringLiteral("VAAPI");
    }

    if (m_hasHardwareEncoder) {
        m_recommendedEncoder = QStringLiteral("auto_gpu");
        const QString gpuUpper = m_detectedGpuName.toUpper();
        const bool hwAv1Gen =
            gpuUpper.contains(QStringLiteral("RTX 40")) ||
            gpuUpper.contains(QStringLiteral("RTX 50")) ||
            gpuUpper.contains(QStringLiteral("RX 7")) ||
            gpuUpper.contains(QStringLiteral("RX 8")) ||
            gpuUpper.contains(QStringLiteral("RX 9")) ||
            gpuUpper.contains(QStringLiteral("ARC "));
        const bool capsHasAv1 =
            (caps.hasNvenc() && caps.nvencAv1) ||
            (caps.hasAmf() && caps.amfAv1) ||
            (caps.hasQsv() && caps.qsvAv1) ||
            (caps.hasVaapi() && caps.vaapiAv1);
        const bool capsHasHevc =
            (caps.hasNvenc() && caps.nvencHevc) ||
            (caps.hasAmf() && caps.amfHevc) ||
            (caps.hasQsv() && caps.qsvHevc) ||
            (caps.hasVaapi() && caps.vaapiHevc);

        if (hwAv1Gen && capsHasAv1) {
            m_recommendedCodec = QStringLiteral("av1");
        } else if (capsHasHevc) {
            m_recommendedCodec = QStringLiteral("hevc");
        } else {
            m_recommendedCodec = QStringLiteral("h264");
        }
    } else {
        m_recommendedEncoder = QStringLiteral("x264");
        m_recommendedCodec = QStringLiteral("h264");
    }

    const bool useCpu = !m_hasHardwareEncoder ||
        (m_config && (m_config->encoderPreference() == QStringLiteral("x264") ||
                      m_config->encoderPreference() == QStringLiteral("cpu_x264")));

    if (useCpu) {
        m_supportedCodecs = {QStringLiteral("h264")};
    } else if (caps.hasNvenc()) {
        if (caps.nvencH264) m_supportedCodecs << QStringLiteral("h264");
        if (caps.nvencHevc) m_supportedCodecs << QStringLiteral("hevc");
        if (caps.nvencAv1) m_supportedCodecs << QStringLiteral("av1");
    } else if (caps.hasAmf()) {
        if (caps.amfH264) m_supportedCodecs << QStringLiteral("h264");
        if (caps.amfHevc) m_supportedCodecs << QStringLiteral("hevc");
        if (caps.amfAv1) m_supportedCodecs << QStringLiteral("av1");
    } else if (caps.hasQsv()) {
        if (caps.qsvH264) m_supportedCodecs << QStringLiteral("h264");
        if (caps.qsvHevc) m_supportedCodecs << QStringLiteral("hevc");
        if (caps.qsvAv1) m_supportedCodecs << QStringLiteral("av1");
    } else if (caps.hasVaapi()) {
        if (caps.vaapiH264) m_supportedCodecs << QStringLiteral("h264");
        if (caps.vaapiHevc) m_supportedCodecs << QStringLiteral("hevc");
        if (caps.vaapiAv1) m_supportedCodecs << QStringLiteral("av1");
    }

    if (m_supportedCodecs.isEmpty()) {
        m_supportedCodecs = {QStringLiteral("h264")};
    }

    if (m_exportQueue) {
        if (useCpu) {
            m_exportQueue->setHardwareEncoderName(QString{});
        } else if (caps.hasNvenc()) {
            m_exportQueue->setHardwareEncoderName(QStringLiteral("h264_nvenc"));
        } else if (caps.hasAmf()) {
            m_exportQueue->setHardwareEncoderName(QStringLiteral("h264_amf"));
        } else if (caps.hasQsv()) {
            m_exportQueue->setHardwareEncoderName(QStringLiteral("h264_qsv"));
        } else if (caps.hasVaapi()) {
            m_exportQueue->setHardwareEncoderName(QStringLiteral("h264_vaapi"));
        } else {
            m_exportQueue->setHardwareEncoderName(QString{});
        }
    }
}

QStringList AppCore::detectedEncoders() const { return m_detectedEncoders; }
QStringList AppCore::supportedCodecs() const { return m_supportedCodecs; }
bool AppCore::nvidiaEncoderMissing() const
{
    return !m_hasHardwareEncoder && m_detectedGpuName.contains(QLatin1String("NVIDIA"), Qt::CaseInsensitive);
}
bool AppCore::hasHardwareEncoder() const { return m_hasHardwareEncoder; }
QString AppCore::primaryGpuEncoderLabel() const { return m_primaryGpuEncoderLabel; }

QString AppCore::detectedHardwareSummary() const
{
    if (!m_detectedGpuName.isEmpty() && !m_detectedCpuName.isEmpty()) {
        return QStringLiteral("%1  ·  %2").arg(m_detectedGpuName, m_detectedCpuName);
    }
    if (!m_detectedGpuName.isEmpty()) {
        return m_detectedGpuName;
    }
    if (!m_detectedCpuName.isEmpty()) {
        return m_detectedCpuName;
    }
    return tr("Sistem donanımı algılandı");
}

QString AppCore::recommendedEncodingLabel() const
{
    const QString prettyCodec = (m_recommendedCodec == QStringLiteral("h264"))
        ? QStringLiteral("H.264")
        : m_recommendedCodec.toUpper();
    if (m_recommendedEncoder == QStringLiteral("auto_gpu") && !m_primaryGpuEncoderLabel.isEmpty()) {
        return QStringLiteral("%1 · %2").arg(m_primaryGpuEncoderLabel, prettyCodec);
    }
    return QStringLiteral("CPU · %1").arg(prettyCodec);
}

QString AppCore::recommendedEncodingReason() const
{
    if (m_recommendedEncoder == QStringLiteral("auto_gpu")) {
        if (m_recommendedCodec == QStringLiteral("av1")) {
            return tr("Ekran kartınız donanım destekli AV1 sunuyor; en küçük boyutta en yüksek kaliteyi sağlar.");
        }
        if (m_recommendedCodec == QStringLiteral("hevc")) {
            return tr("Ekran kartınızda en az yükle yüksek sıkıştırma verimliliği sağlar.");
        }
        return tr("Donanım kodlayıcısı ile işlemci yükünü azaltır ve en geniş uyumluluğu sunar.");
    }
    return tr("Donanım kodlayıcısı bulunamadı; işlemciyle kodlama önerilir.");
}

bool AppCore::isUsingRecommendedEncoding() const
{
    if (!m_config) {
        return false;
    }
    const QString curEnc = (m_config->encoderPreference() == QStringLiteral("x264") ||
                            m_config->encoderPreference() == QStringLiteral("cpu_x264"))
        ? QStringLiteral("x264")
        : QStringLiteral("auto_gpu");
    return curEnc == m_recommendedEncoder &&
        m_config->videoCodec().toLower() == m_recommendedCodec;
}

bool AppCore::shouldDisableHwDecode() const
{
    if (!m_config || !m_config->disableHwDecodeDuringGame()) {
        return false;
    }
    if (replayArmed() || recordingActive()) {
        return true;
    }
    return m_captureBackend && m_captureBackend->getActiveWindow().isLikelyGame;
}

void AppCore::applyRecommendedEncoding()
{
    if (!m_config || isUsingRecommendedEncoding()) {
        return;
    }
    storeRecommendedEncoding();
    syncActiveCaptureConfig(true);
    emit captureStateChanged();
}

void AppCore::storeRecommendedEncoding()
{
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("encoder"), m_recommendedEncoder);
    refreshEncoderMetadata();
    const QString targetCodec = m_supportedCodecs.contains(m_recommendedCodec)
        ? m_recommendedCodec
        : m_supportedCodecs.first();
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("codec"), targetCodec);
}

}
