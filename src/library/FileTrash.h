#pragma once

#include <QString>

namespace fragman::file_trash {

// The library keeps deleted files in a hidden folder next to where they were, so that putting one
// there or back is only a rename. Both return the new path, or nothing when the file is held or cannot move.
inline constexpr const char* kFolder = ".fragman-trash";
// Used until 0.2.3. Other programs have folders of this name as well, so nothing in it is taken over.
inline constexpr const char* kOldFolder = ".trash";
QString moveIn(const QString& path);
QString moveOut(const QString& path);
bool isInTrash(const QString& path);
// Whether a file in the trash may be erased without the user asking for that very file.
bool mayExpire(const QString& path);
// The place a file in the folder came from. Empty for a path that is not in the trash.
QString originalPath(const QString& path);

// Deletes a file for good. One that is already gone counts as deleted.
bool erase(const QString& path);

// A held file stays where it is until every hold on it is released.
void hold(const QString& path);
void release(const QString& path);

bool isMediaFile(const QString& path);
// Names that Fragman gives to its files contain the time of the recording.
bool hasOwnName(const QString& path);

}
