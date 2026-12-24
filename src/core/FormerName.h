#pragma once

#include <QString>
#include <QStringList>

// Up to 0.1.4 the application was called ClipStudio. These functions carry an existing installation over.
namespace fragman::former_name {

// Names the application. Settings and library stay in the old folder if that is where they are, so that an
// update that has to be rolled back finds them unchanged.
void applyApplicationName();

#ifdef _WIN32
// Renames the shortcuts in "folders" that start the old executable in "appDir".
void renameShortcuts(const QStringList& folders, const QString& appDir);
// Shortcuts and entries an automatic update cannot reach. Only for an installed copy.
void updateInstallation(const QString& appDir);
#else
// Removes the menu entry written by an AppImage with the old name.
void removeDesktopEntry();
#endif

}
