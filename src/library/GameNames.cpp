#include "library/GameNames.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>

#ifdef Q_OS_WIN
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <string>
#include <vector>
#endif

namespace fragman::game_names {

namespace {

const QHash<QString, QString>& knownProcesses()
{
    static const QHash<QString, QString> names{
        {QStringLiteral("league of legends"), QStringLiteral("League of Legends")},
        {QStringLiteral("leagueclientux"), QStringLiteral("League of Legends")},
        {QStringLiteral("leagueclient"), QStringLiteral("League of Legends")},
        {QStringLiteral("valorant"), QStringLiteral("VALORANT")},
        {QStringLiteral("valorant-win64-shipping"), QStringLiteral("VALORANT")},
        {QStringLiteral("cs2"), QStringLiteral("Counter-Strike 2")},
        {QStringLiteral("csgo"), QStringLiteral("Counter-Strike: Global Offensive")},
        {QStringLiteral("dota2"), QStringLiteral("Dota 2")},
        {QStringLiteral("r5apex"), QStringLiteral("Apex Legends")},
        {QStringLiteral("r5apex_dx12"), QStringLiteral("Apex Legends")},
        {QStringLiteral("fortniteclient-win64-shipping"), QStringLiteral("Fortnite")},
        {QStringLiteral("overwatch"), QStringLiteral("Overwatch 2")},
        {QStringLiteral("rocketleague"), QStringLiteral("Rocket League")},
        {QStringLiteral("rainbowsix"), QStringLiteral("Rainbow Six Siege")},
        {QStringLiteral("rainbowsix_vulkan"), QStringLiteral("Rainbow Six Siege")},
        {QStringLiteral("rainbowsix_dx11"), QStringLiteral("Rainbow Six Siege")},
        {QStringLiteral("tslgame"), QStringLiteral("PUBG: BATTLEGROUNDS")},
        {QStringLiteral("rustclient"), QStringLiteral("Rust")},
        {QStringLiteral("gta5"), QStringLiteral("Grand Theft Auto V")},
        {QStringLiteral("gta5_enhanced"), QStringLiteral("Grand Theft Auto V")},
        {QStringLiteral("rdr2"), QStringLiteral("Red Dead Redemption 2")},
        {QStringLiteral("eldenring"), QStringLiteral("ELDEN RING")},
        {QStringLiteral("cyberpunk2077"), QStringLiteral("Cyberpunk 2077")},
        {QStringLiteral("witcher3"), QStringLiteral("The Witcher 3")},
        {QStringLiteral("bg3"), QStringLiteral("Baldur's Gate 3")},
        {QStringLiteral("bg3_dx11"), QStringLiteral("Baldur's Gate 3")},
        {QStringLiteral("marvel-win64-shipping"), QStringLiteral("Marvel Rivals")},
        {QStringLiteral("deadlock"), QStringLiteral("Deadlock")},
        {QStringLiteral("project8"), QStringLiteral("Deadlock")},
        {QStringLiteral("hl2"), QStringLiteral("Half-Life 2")},
        {QStringLiteral("tf_win64"), QStringLiteral("Team Fortress 2")},
        {QStringLiteral("robloxplayerbeta"), QStringLiteral("Roblox")},
        {QStringLiteral("minecraft.windows"), QStringLiteral("Minecraft")},
        {QStringLiteral("genshinimpact"), QStringLiteral("Genshin Impact")},
        {QStringLiteral("starrail"), QStringLiteral("Honkai: Star Rail")},
        {QStringLiteral("zenlesszonezero"), QStringLiteral("Zenless Zone Zero")},
        {QStringLiteral("deadbydaylight-win64-shipping"), QStringLiteral("Dead by Daylight")},
        {QStringLiteral("escapefromtarkov"), QStringLiteral("Escape from Tarkov")},
        {QStringLiteral("destiny2"), QStringLiteral("Destiny 2")},
        {QStringLiteral("helldivers2"), QStringLiteral("HELLDIVERS 2")},
        {QStringLiteral("warframe.x64"), QStringLiteral("Warframe")},
        {QStringLiteral("wow"), QStringLiteral("World of Warcraft")},
        {QStringLiteral("eurotrucks2"), QStringLiteral("Euro Truck Simulator 2")},
        {QStringLiteral("palworld-win64-shipping"), QStringLiteral("Palworld")},
        {QStringLiteral("factorygamesteam-win64-shipping"), QStringLiteral("Satisfactory")},
        {QStringLiteral("cod"), QStringLiteral("Call of Duty")},
    };
    return names;
}

bool isHelperProcess(const QString& lower)
{
    static const QStringList helpers{
        QStringLiteral("fragman"), QStringLiteral("clipstudio"), QStringLiteral("desktop"), QStringLiteral("steam"),
        QStringLiteral("steamwebhelper"), QStringLiteral("explorer"), QStringLiteral("riotclientux"),
        QStringLiteral("riotclientservices"), QStringLiteral("riot client"),
        QStringLiteral("epicgameslauncher"), QStringLiteral("discord"), QStringLiteral("chrome"),
        QStringLiteral("firefox"), QStringLiteral("msedge"), QStringLiteral("brave"), QStringLiteral("opera"),
        QStringLiteral("whatsapp"), QStringLiteral("whatsapp.root"), QStringLiteral("applicationframehost"),
        QStringLiteral("searchhost"), QStringLiteral("shellexperiencehost"), QStringLiteral("plasmashell"),
        QStringLiteral("t3 code"), QStringLiteral("t3code"), QStringLiteral("code"),
        QStringLiteral("windowsterminal"), QStringLiteral("snippingtool"),
    };
    return helpers.contains(lower);
}

bool isRuntimeProcess(const QString& lower)
{
    return lower == QStringLiteral("javaw") || lower == QStringLiteral("java") ||
        lower.startsWith(QStringLiteral("wine")) || lower.startsWith(QStringLiteral("proton")) ||
        lower == QStringLiteral("gamescope");
}

QString baseName(const QString& processName)
{
    QString name = processName.trimmed();
    name.replace(QLatin1Char('\\'), QLatin1Char('/'));
    name = name.section(QLatin1Char('/'), -1);
    if (name.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) {
        name.chop(4);
    }
    return name;
}

QString cleanTitle(const QString& title)
{
    static const QRegularExpression marks(QStringLiteral("[\\x{2122}\\x{00AE}\\x{00A9}]"));
    static const QRegularExpression brackets(QStringLiteral("\\s*[\\(\\[].*$"));
    static const QRegularExpression version(QStringLiteral("[\\s*]+v?\\d+\\.\\d+.*$"));
    QString text = title;
    text.remove(marks);
    text.remove(brackets);
    text.remove(version);
    text = text.simplified();
    return text.size() <= 48 ? text : QString();
}

}

QString fromKnownProcess(const QString& processName)
{
    return knownProcesses().value(baseName(processName).toLower());
}

bool isLobby(const QString& processName)
{
    return baseName(processName).startsWith(QStringLiteral("leagueclient"), Qt::CaseInsensitive);
}

QString fromProcess(const QString& processName)
{
    const QString base = baseName(processName);
    const QString lower = base.toLower();
    if (base.isEmpty() || isHelperProcess(lower)) {
        return {};
    }
    const QString known = knownProcesses().value(lower);
    if (!known.isEmpty()) {
        return known;
    }
    static const QRegularExpression shipping(
        QStringLiteral("[-_ ](win64|wingdk|win32|linux)([-_ ]shipping)?$|[-_ ]shipping$"),
        QRegularExpression::CaseInsensitiveOption);
    QString cleaned = base;
    cleaned.remove(shipping);
    return cleaned.isEmpty() ? base : cleaned;
}

QString appLabel(const QString& processName)
{
    static const QHash<QString, QString> apps{
        {QStringLiteral("steam"), QStringLiteral("Steam")},
        {QStringLiteral("steamwebhelper"), QStringLiteral("Steam")},
        {QStringLiteral("riotclientux"), QStringLiteral("Riot Client")},
        {QStringLiteral("riotclientservices"), QStringLiteral("Riot Client")},
        {QStringLiteral("riot client"), QStringLiteral("Riot Client")},
        {QStringLiteral("epicgameslauncher"), QStringLiteral("Epic Games")},
        {QStringLiteral("discord"), QStringLiteral("Discord")},
        {QStringLiteral("chrome"), QStringLiteral("Chrome")},
        {QStringLiteral("firefox"), QStringLiteral("Firefox")},
        {QStringLiteral("msedge"), QStringLiteral("Edge")},
        {QStringLiteral("brave"), QStringLiteral("Brave")},
        {QStringLiteral("opera"), QStringLiteral("Opera")},
        {QStringLiteral("whatsapp"), QStringLiteral("WhatsApp")},
        {QStringLiteral("whatsapp.root"), QStringLiteral("WhatsApp")},
        {QStringLiteral("code"), QStringLiteral("VS Code")},
        {QStringLiteral("t3 code"), QStringLiteral("T3 Code")},
        {QStringLiteral("t3code"), QStringLiteral("T3 Code")},
        {QStringLiteral("windowsterminal"), QStringLiteral("Terminal")},
    };
    const QString app = apps.value(baseName(processName).toLower());
    return app.isEmpty() ? fromProcess(processName) : app;
}

QString programLabel(const QString& executablePath)
{
    const QString name = QFileInfo(executablePath).fileName();
    const QString label = appLabel(name);
    if (!fromKnownProcess(name).isEmpty() || (!label.isEmpty() && label != fromProcess(name))) {
        return label;
    }
#ifdef Q_OS_WIN
    const std::wstring path = QDir::toNativeSeparators(executablePath).toStdWString();
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), nullptr);
    std::vector<char> data(size);
    struct Translation {
        WORD language;
        WORD codepage;
    }* translation = nullptr;
    UINT length = 0;
    if (size > 0 && GetFileVersionInfoW(path.c_str(), 0, size, data.data()) &&
        VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&translation), &length) &&
        length >= sizeof(Translation)) {
        const QString key = QStringLiteral("\\StringFileInfo\\%1%2\\FileDescription")
                                .arg(translation->language, 4, 16, QLatin1Char('0'))
                                .arg(translation->codepage, 4, 16, QLatin1Char('0'));
        wchar_t* text = nullptr;
        if (VerQueryValueW(data.data(), key.toStdWString().c_str(), reinterpret_cast<void**>(&text), &length) && length > 1) {
            const QString described = QString::fromWCharArray(text).trimmed();
            constexpr int kLongestName = 40;
            if (!described.isEmpty() && described.size() <= kLongestName) {
                return described;
            }
        }
    }
#endif
    return label.isEmpty() ? QFileInfo(name).completeBaseName() : label;
}

QString fromWindow(const QString& processName, const QString& windowTitle, bool likelyGame)
{
    const QString known = fromKnownProcess(processName);
    if (!known.isEmpty()) {
        return known;
    }
    const QString lower = baseName(processName).toLower();
    if (!likelyGame || isHelperProcess(lower)) {
        return {};
    }
    const QString title = cleanTitle(windowTitle);
    if (!title.isEmpty()) {
        return title;
    }
    return isRuntimeProcess(lower) ? QString() : fromProcess(processName);
}

}
