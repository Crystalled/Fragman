#include "library/MediaText.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QLocale>
#include <QStringList>

namespace clipstudio::media_text {

namespace {

bool g_turkish = false;

QLocale locale()
{
    return g_turkish ? QLocale(QLocale::Turkish, QLocale::Turkey)
                     : QLocale(QLocale::English, QLocale::UnitedStates);
}

QString format(qint64 epochMs, bool weekday)
{
    if (epochMs <= 0) {
        return {};
    }
    const QDate date = QDateTime::fromMSecsSinceEpoch(epochMs).date();
    const bool sameYear = date.year() == QDate::currentDate().year();
    QString pattern;
    if (g_turkish) {
        pattern = sameYear ? QStringLiteral("d MMMM") : QStringLiteral("d MMMM yyyy");
        if (weekday) {
            pattern += QStringLiteral(" dddd");
        }
    } else {
        pattern = sameYear ? QStringLiteral("MMMM d") : QStringLiteral("MMMM d, yyyy");
        if (weekday) {
            pattern.prepend(QStringLiteral("dddd, "));
        }
    }
    return locale().toString(date, pattern);
}

QString fold(const QString& text)
{
    QString folded = QLocale(QLocale::Turkish, QLocale::Turkey).toLower(text);
    folded.replace(QChar(0x0131), QLatin1Char('i'));
    folded = folded.normalized(QString::NormalizationForm_D);
    folded.removeIf([](QChar c) { return c.category() == QChar::Mark_NonSpacing; });
    return folded;
}

}

void setLanguage(const QString& language)
{
    g_turkish = language.startsWith(QStringLiteral("tr"));
}

QString shortDate(qint64 epochMs) { return format(epochMs, false); }
QString longDate(qint64 epochMs) { return format(epochMs, true); }

QString dayLabel(qint64 epochMs)
{
    if (epochMs <= 0) {
        return {};
    }
    const QDate date = QDateTime::fromMSecsSinceEpoch(epochMs).date();
    const qint64 daysAgo = date.daysTo(QDate::currentDate());
    if (daysAgo == 0) {
        return QCoreApplication::translate("MediaText", "Bugün");
    }
    if (daysAgo == 1) {
        return QCoreApplication::translate("MediaText", "Dün");
    }
    if (daysAgo > 1 && daysAgo < 7) {
        return locale().toString(date, QStringLiteral("dddd"));
    }
    return shortDate(epochMs);
}

QString title(const MediaItem& item)
{
    if (!item.title.isEmpty()) {
        return item.title;
    }
    return item.gameName.isEmpty() ? longDate(item.createdAtMs) : item.gameName;
}

QString subtitle(const MediaItem& item)
{
    return item.title.isEmpty() && item.gameName.isEmpty() ? QString() : shortDate(item.createdAtMs);
}

bool matches(const MediaItem& item, const QString& query)
{
    const QStringList words = fold(query).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (words.isEmpty()) {
        return true;
    }
    const QString haystack = fold(QStringList{
        item.title, item.gameName, item.fileName, item.windowTitle,
        longDate(item.createdAtMs), dayLabel(item.createdAtMs),
        QDateTime::fromMSecsSinceEpoch(item.createdAtMs).toString(QStringLiteral("dd.MM.yyyy"))}.join(QLatin1Char('\n')));
    for (const QString& word : words) {
        if (!haystack.contains(word)) {
            return false;
        }
    }
    return true;
}

}
