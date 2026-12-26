#pragma once

class QScreen;
class QWindow;

namespace fragman::layer_shell {

// GNOME has no layer shell, windows made for it never show up there.
bool available();
// Puts a window that was not shown yet above everything on the screen, games and panels included.
bool cover(QWindow* window, QScreen* screen);

}
