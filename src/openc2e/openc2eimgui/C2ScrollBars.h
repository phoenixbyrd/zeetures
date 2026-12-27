// Removed on Android (c2-android9, James: "Remove the scrollbars"):
// camera pan is two-finger drag / Places / follow. Guarded out so
// no scroll-bar code or strings ship in the Android binary.
#ifndef __ANDROID__
#pragma once

namespace Openc2eImgui {

void DrawC2ScrollBars();
bool AreC2ScrollBarsShown();
void SetC2ScrollBarsShown(bool shown);
int GetC2ScrollBarThickness(); // 0 when hidden

} // namespace Openc2eImgui

#endif // __ANDROID__
