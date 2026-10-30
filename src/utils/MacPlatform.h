#pragma once

#include <QtGlobal>

namespace MacPlatform {

#ifdef Q_OS_MACOS
void setDockIconVisible(bool visible);
bool isDockIconVisible();
void activateApplication();
#else
inline void setDockIconVisible(bool visible) { Q_UNUSED(visible); }
inline bool isDockIconVisible() { return true; }
inline void activateApplication() {}
#endif

} // namespace MacPlatform
