#pragma once

class QWindow;

namespace fragman::shortcut_inhibitor {

// While held, keys of the desktop's own shortcuts reach the window instead of starting them.
void hold(QWindow* window);
void release();

}
