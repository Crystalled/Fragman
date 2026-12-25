#include "core/ProblemReport.h"

#include <QDir>
#include <QRegularExpression>
#include <QStringList>

namespace fragman::problem_report {

namespace {

// GitHub answers longer addresses with an error, and signing in first makes them longer.
constexpr int kMaxUrlBytes = 5000;

int encodedSize(const QString& text)
{
    return static_cast<int>(QUrl::toPercentEncoding(text).size());
}

}

QString withoutPersonal(QString text, const QString& home, const QString& user)
{
    if (!home.isEmpty()) {
        text.replace(QDir::fromNativeSeparators(home), QStringLiteral("~"), Qt::CaseInsensitive);
        text.replace(QString(home).replace(QLatin1Char('/'), QLatin1Char('\\')), QStringLiteral("~"), Qt::CaseInsensitive);
    }
    // Shorter names are likely to be part of ordinary words.
    constexpr qsizetype kShortestName = 3;
    if (user.size() >= kShortestName) {
        const QRegularExpression name(
            QStringLiteral("(?<!\\w)%1(?!\\w)").arg(QRegularExpression::escape(user)),
            QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
        text.replace(name, QStringLiteral("user"));
    }
    return text;
}

QString excerpt(const QString& log, int maxEncodedBytes)
{
    static const QRegularExpression date(QStringLiteral("^\\[\\d{4}-\\d{2}-\\d{2} "));
    QStringList lines;
    for (QString line : log.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        line = line.trimmed();
        // Only the first line of a longer message starts with a date.
        if (line.contains(date)) {
            lines.append(line.replace(date, QStringLiteral("[")));
        }
    }

    QList<bool> kept(lines.size(), false);
    int left = maxEncodedBytes;
    const auto keep = [&](qsizetype index) {
        const int size = encodedSize(lines.at(index) + QLatin1Char('\n'));
        if (size > left) {
            return false;
        }
        left -= size;
        kept[index] = true;
        return true;
    };
    for (qsizetype i = lines.size() - 1; i >= 0 && left > maxEncodedBytes / 2; --i) {
        if (lines.at(i).contains(QStringLiteral("[warning]")) || lines.at(i).contains(QStringLiteral("[error]")) ||
            lines.at(i).contains(QStringLiteral("[critical]"))) {
            keep(i);
        }
    }
    for (qsizetype i = lines.size() - 1; i >= 0; --i) {
        if (!kept.at(i) && !keep(i)) {
            break;
        }
    }

    QStringList result;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (kept.at(i)) {
            result.append(lines.at(i));
        }
    }
    return result.join(QLatin1Char('\n'));
}

QUrl issueUrl(const QString& what, const QString& version, const QString& system, const QString& log)
{
    const auto field = [](const char* name, const QString& value) {
        return QByteArray("&") + name + '=' + QUrl::toPercentEncoding(value);
    };
    QByteArray url = "https://github.com/Crystalled/Fragman/issues/new?template=bug_report.yml";
    url += field("version", version) + field("system", system) + field("what", what);
    if (const int left = kMaxUrlBytes - static_cast<int>(url.size()); left > 200) {
        url += field("log", excerpt(log, left - 8));
    }
    return QUrl::fromEncoded(url);
}

QUrl mailUrl(const QString& address, const QString& what, const QString& version, const QString& system, const QString& log)
{
    constexpr int kMaxMailBytes = 1900;
    const QByteArray start = "mailto:" + address.toUtf8() + "?subject=" + QUrl::toPercentEncoding(QStringLiteral("Fragman ") + version) + "&body=";
    const auto encoded = [](QString text) {
        return QUrl::toPercentEncoding(text.replace(QLatin1Char('\n'), QStringLiteral("\r\n")));
    };
    QString shortened = what;
    while (!shortened.isEmpty() && start.size() + encoded(shortened).size() > kMaxMailBytes - 300) {
        shortened.chop(10);
    }
    QByteArray body = encoded(shortened + QStringLiteral("\n\n") + system + QStringLiteral("\n\n"));
    if (const int left = kMaxMailBytes - static_cast<int>(start.size() + body.size()); left > 100) {
        // Every line break takes three bytes more here.
        body += encoded(excerpt(log, left * 9 / 10));
    }
    return QUrl::fromEncoded(start + body);
}

}
