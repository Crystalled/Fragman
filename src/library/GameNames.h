#pragma once

#include <QString>

namespace clipstudio::game_names {

QString fromKnownProcess(const QString& processName);
QString fromProcess(const QString& processName);
// Name to show for any program, including the ones that are not games.
QString appLabel(const QString& processName);
QString fromWindow(const QString& processName, const QString& windowTitle, bool likelyGame);

}
