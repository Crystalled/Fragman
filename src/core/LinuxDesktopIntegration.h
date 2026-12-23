#pragma once

#include <QString>

namespace clipstudio {

QString desktopAppId();

QString launchCommandPath();

QString desktopExecArgument(const QString& argument);

bool ensureDesktopEntry();

bool registerPortalAppId();

}
