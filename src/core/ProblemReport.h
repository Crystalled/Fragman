#pragma once

#include <QString>
#include <QUrl>

namespace fragman::problem_report {

// Takes the home folder and the user name out of a text that others will see.
QString withoutPersonal(QString text, const QString& home, const QString& user);

// The warnings and the end of a log, short enough to be part of a web address.
QString excerpt(const QString& log, int maxEncodedBytes);

// Reports by mail go here. While it is empty, only GitHub is offered.
inline constexpr const char* kMailAddress = "fragman.app@proton.me";

// The bug form of the project with everything filled in.
QUrl issueUrl(const QString& what, const QString& version, const QString& system, const QString& log);

// A new message in the mail program. Those take less text than a browser.
QUrl mailUrl(const QString& address, const QString& what, const QString& version, const QString& system, const QString& log);

}
