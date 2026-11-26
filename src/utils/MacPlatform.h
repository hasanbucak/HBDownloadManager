#pragma once

#include <QtGlobal>
#include <functional>

namespace MacPlatform {

#ifdef Q_OS_MACOS
void setDockIconVisible(bool visible);
bool isDockIconVisible();
void activateApplication();
void installReopenHandler(const std::function<void()> &onReopen);
#else
inline void setDockIconVisible(bool visible) { Q_UNUSED(visible); }
inline bool isDockIconVisible() { return true; }
inline void activateApplication() {}
inline void installReopenHandler(const std::function<void()> &onReopen) { Q_UNUSED(onReopen); }
#endif

} // namespace MacPlatform
