#pragma once

#include <QString>

namespace fragman::file_trash {

// Moves a file to the Recycle Bin (or the Trash). Drives without one lose the file for good.
// Fails while another program, such as the player, still holds the file.
bool discard(const QString& path);

// Tests delete files that nobody wants to find in their Recycle Bin.
void setPermanent(bool permanent);

}
