#pragma once

#include <QString>

namespace fragman {

QString desktopAppId();

QString ownAppImage();
QString launchCommandPath();

QString desktopExecArgument(const QString& argument);

bool ensureDesktopEntry();

bool registerPortalAppId();

void keepAppImageMounted();

}
