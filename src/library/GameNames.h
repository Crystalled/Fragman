#pragma once

#include <QString>

namespace fragman::game_names {

QString fromKnownProcess(const QString& processName);
QString fromProcess(const QString& processName);
// The lobby of a game, which stays open when no match is running.
bool isLobby(const QString& processName);
// Name to show for any program, including the ones that are not games.
QString appLabel(const QString& processName);
// Same for a full path, asks the file itself for names that are not known.
QString programLabel(const QString& executablePath);
QString fromWindow(const QString& processName, const QString& windowTitle, bool likelyGame);

}
