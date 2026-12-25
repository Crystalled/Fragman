#pragma once

#include <QString>

namespace fragman::file_trash {

// The library keeps deleted files in a hidden folder next to where they were, so that putting one
// there or back is only a rename. Both return the new path, or nothing when the file is held or cannot move.
inline constexpr const char* kFolder = ".trash";
QString moveIn(const QString& path);
QString moveOut(const QString& path);
// The place a file in the folder came from.
QString originalPath(const QString& path);

// Deletes a file for good. One that is already gone counts as deleted.
bool erase(const QString& path);

// Moves a file to the Recycle Bin (or the Trash). Drives without one lose the file for good.
// Fails while another program, such as the player, still holds the file.
bool discard(const QString& path);

// Tests delete files that nobody wants to find in their Recycle Bin.
void setPermanent(bool permanent);

}
